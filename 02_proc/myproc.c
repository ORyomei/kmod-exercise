#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("test");
MODULE_DESCRIPTION("Proc filesystem example");

#define PROC_NAME "my_module"
#define MSG "Hello from /proc/my_module!\n"

static struct proc_dir_entry *proc_entry;

static ssize_t my_proc_read(struct file *file, char __user *buf,
			    size_t count, loff_t *pos)
{
	size_t len = strlen(MSG);

	if (*pos >= len)
		return 0;

	if (count > len - *pos)
		count = len - *pos;

	if (copy_to_user(buf, MSG + *pos, count))
		return -EFAULT;

	*pos += count;
	return count;
}

static const struct proc_ops my_proc_ops = {
	.proc_read = my_proc_read,
};

static int __init myproc_init(void)
{
	proc_entry = proc_create(PROC_NAME, 0444, NULL, &my_proc_ops);
	if (!proc_entry) {
		pr_err("myproc: failed to create /proc/%s\n", PROC_NAME);
		return -ENOMEM;
	}
	pr_info("myproc: /proc/%s created\n", PROC_NAME);
	return 0;
}

static void __exit myproc_exit(void)
{
	proc_remove(proc_entry);
	pr_info("myproc: /proc/%s removed\n", PROC_NAME);
}

module_init(myproc_init);
module_exit(myproc_exit);
