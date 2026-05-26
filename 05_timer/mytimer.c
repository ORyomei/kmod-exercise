#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/timer.h>
#include <linux/jiffies.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("test");
MODULE_DESCRIPTION("Kernel timer example");

static struct timer_list my_timer;
static unsigned long counter;

static void timer_callback(struct timer_list *t)
{
	counter++;
	pr_info("mytimer: tick #%lu\n", counter);
	mod_timer(&my_timer, jiffies + HZ); /* 1秒後に再発火 */
}

static int __init mytimer_init(void)
{
	counter = 0;
	timer_setup(&my_timer, timer_callback, 0);
	mod_timer(&my_timer, jiffies + HZ);
	pr_info("mytimer: started\n");
	return 0;
}

static void __exit mytimer_exit(void)
{
	timer_delete_sync(&my_timer);
	pr_info("mytimer: stopped (count=%lu)\n", counter);
}

module_init(mytimer_init);
module_exit(mytimer_exit);
