#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("test");
MODULE_DESCRIPTION("Sysfs attribute example");

static int value;
static struct kobject *my_kobj;

static ssize_t value_show(struct kobject *kobj, struct kobj_attribute *attr,
			  char *buf)
{
	return sysfs_emit(buf, "%d\n", value);
}

static ssize_t value_store(struct kobject *kobj, struct kobj_attribute *attr,
			   const char *buf, size_t count)
{
	int ret;

	ret = kstrtoint(buf, 10, &value);
	if (ret < 0)
		return ret;

	return count;
}

static struct kobj_attribute value_attr =
	__ATTR(value, 0664, value_show, value_store);

static int __init mysysfs_init(void)
{
	int ret;

	my_kobj = kobject_create_and_add("my_module", kernel_kobj);
	if (!my_kobj)
		return -ENOMEM;

	ret = sysfs_create_file(my_kobj, &value_attr.attr);
	if (ret) {
		kobject_put(my_kobj);
		return ret;
	}

	pr_info("mysysfs: /sys/kernel/my_module/value created\n");
	return 0;
}

static void __exit mysysfs_exit(void)
{
	sysfs_remove_file(my_kobj, &value_attr.attr);
	kobject_put(my_kobj);
	pr_info("mysysfs: removed\n");
}

module_init(mysysfs_init);
module_exit(mysysfs_exit);
