#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("test");
MODULE_DESCRIPTION("Character device example");

#define DEVICE_NAME "mydev"
#define BUF_SIZE 256

static dev_t dev_num;
static struct cdev my_cdev;
static struct class *my_class;
static char kbuf[BUF_SIZE];
static size_t kbuf_len;

static int mydev_open(struct inode *inode, struct file *file)
{
	pr_info("mydev: opened\n");
	return 0;
}

static int mydev_release(struct inode *inode, struct file *file)
{
	pr_info("mydev: closed\n");
	return 0;
}

static ssize_t mydev_read(struct file *file, char __user *buf,
			  size_t count, loff_t *pos)
{
	if (*pos >= kbuf_len)
		return 0;

	if (count > kbuf_len - *pos)
		count = kbuf_len - *pos;

	if (copy_to_user(buf, kbuf + *pos, count))
		return -EFAULT;

	*pos += count;
	return count;
}

static ssize_t mydev_write(struct file *file, const char __user *buf,
			   size_t count, loff_t *pos)
{
	if (count > BUF_SIZE - 1)
		count = BUF_SIZE - 1;

	if (copy_from_user(kbuf, buf, count))
		return -EFAULT;

	kbuf[count] = '\0';
	kbuf_len = count;
	*pos = count;
	return count;
}

static const struct file_operations mydev_fops = {
	.owner   = THIS_MODULE,
	.open    = mydev_open,
	.release = mydev_release,
	.read    = mydev_read,
	.write   = mydev_write,
};

static int __init mydev_init(void)
{
	int ret;

	ret = alloc_chrdev_region(&dev_num, 0, 1, DEVICE_NAME);
	if (ret < 0) {
		pr_err("mydev: alloc_chrdev_region failed\n");
		return ret;
	}

	cdev_init(&my_cdev, &mydev_fops);
	my_cdev.owner = THIS_MODULE;

	ret = cdev_add(&my_cdev, dev_num, 1);
	if (ret < 0) {
		unregister_chrdev_region(dev_num, 1);
		pr_err("mydev: cdev_add failed\n");
		return ret;
	}

	my_class = class_create(DEVICE_NAME);
	if (IS_ERR(my_class)) {
		cdev_del(&my_cdev);
		unregister_chrdev_region(dev_num, 1);
		pr_err("mydev: class_create failed\n");
		return PTR_ERR(my_class);
	}

	if (IS_ERR(device_create(my_class, NULL, dev_num, NULL, DEVICE_NAME))) {
		class_destroy(my_class);
		cdev_del(&my_cdev);
		unregister_chrdev_region(dev_num, 1);
		pr_err("mydev: device_create failed\n");
		return -ENOMEM;
	}

	pr_info("mydev: registered (major=%d, minor=%d)\n",
		MAJOR(dev_num), MINOR(dev_num));
	return 0;
}

static void __exit mydev_exit(void)
{
	device_destroy(my_class, dev_num);
	class_destroy(my_class);
	cdev_del(&my_cdev);
	unregister_chrdev_region(dev_num, 1);
	pr_info("mydev: unregistered\n");
}

module_init(mydev_init);
module_exit(mydev_exit);
