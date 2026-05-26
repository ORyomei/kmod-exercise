#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("test");
MODULE_DESCRIPTION("Final exercise: /dev/mycounter with timer");

#define DEVICE_NAME "mycounter"

static dev_t dev_num;
static struct cdev my_cdev;
static struct class *my_class;
static struct timer_list my_timer;
static DEFINE_MUTEX(counter_lock);
static unsigned long counter;

/* --- timer --- */

static void timer_callback(struct timer_list *t)
{
	mutex_lock(&counter_lock);
	counter++;
	mutex_unlock(&counter_lock);
	mod_timer(&my_timer, jiffies + HZ);
}

/* --- file operations --- */

static int mycounter_open(struct inode *inode, struct file *file)
{
	return 0;
}

static int mycounter_release(struct inode *inode, struct file *file)
{
	return 0;
}

static ssize_t mycounter_read(struct file *file, char __user *buf,
			      size_t count, loff_t *pos)
{
	char tmp[32];
	int len;

	mutex_lock(&counter_lock);
	len = snprintf(tmp, sizeof(tmp), "%lu\n", counter);
	mutex_unlock(&counter_lock);

	if (*pos >= len)
		return 0;

	if (count > len - *pos)
		count = len - *pos;

	if (copy_to_user(buf, tmp + *pos, count))
		return -EFAULT;

	*pos += count;
	return count;
}

static ssize_t mycounter_write(struct file *file, const char __user *buf,
			       size_t count, loff_t *pos)
{
	char tmp[32];
	unsigned long val;
	int ret;

	if (count >= sizeof(tmp))
		count = sizeof(tmp) - 1;

	if (copy_from_user(tmp, buf, count))
		return -EFAULT;

	tmp[count] = '\0';

	ret = kstrtoul(tmp, 10, &val);
	if (ret)
		return ret;

	mutex_lock(&counter_lock);
	counter = val;
	mutex_unlock(&counter_lock);

	return count;
}

static const struct file_operations mycounter_fops = {
	.owner   = THIS_MODULE,
	.open    = mycounter_open,
	.release = mycounter_release,
	.read    = mycounter_read,
	.write   = mycounter_write,
};

/* --- init / exit --- */

static int __init mycounter_init(void)
{
	int ret;

	counter = 0;

	ret = alloc_chrdev_region(&dev_num, 0, 1, DEVICE_NAME);
	if (ret < 0)
		return ret;

	cdev_init(&my_cdev, &mycounter_fops);
	my_cdev.owner = THIS_MODULE;

	ret = cdev_add(&my_cdev, dev_num, 1);
	if (ret < 0)
		goto err_region;

	my_class = class_create(DEVICE_NAME);
	if (IS_ERR(my_class)) {
		ret = PTR_ERR(my_class);
		goto err_cdev;
	}

	if (IS_ERR(device_create(my_class, NULL, dev_num, NULL, DEVICE_NAME))) {
		ret = -ENOMEM;
		goto err_class;
	}

	timer_setup(&my_timer, timer_callback, 0);
	mod_timer(&my_timer, jiffies + HZ);

	pr_info("mycounter: ready (major=%d)\n", MAJOR(dev_num));
	return 0;

err_class:
	class_destroy(my_class);
err_cdev:
	cdev_del(&my_cdev);
err_region:
	unregister_chrdev_region(dev_num, 1);
	return ret;
}

static void __exit mycounter_exit(void)
{
	timer_delete_sync(&my_timer);
	device_destroy(my_class, dev_num);
	class_destroy(my_class);
	cdev_del(&my_cdev);
	unregister_chrdev_region(dev_num, 1);
	pr_info("mycounter: removed\n");
}

module_init(mycounter_init);
module_exit(mycounter_exit);
