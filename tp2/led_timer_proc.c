// SPDX-License-Identifier: GPL-2.0
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/proc_fs.h>
#include <linux/timer.h>
#include <linux/uaccess.h>

#define GPIO1_BASE       0xFF709000UL
#define GPIO1_SPAN       0x1000UL
#define GPIO_SWPORTA_DR  0x00
#define GPIO_SWPORTA_DDR 0x04
#define HPS_LED_BIT      BIT(24)

MODULE_LICENSE("GPL");
MODULE_AUTHOR("ENSEA");
MODULE_DESCRIPTION("TP2 - Clignotement LED HPS avec timer logiciel et periode configurable via procfs");

static char *proc_name = "hps_led_period";
module_param(proc_name, charp, 0444);
MODULE_PARM_DESC(proc_name, "Nom du fichier cree dans /proc (defaut: hps_led_period)");

static void __iomem *gpio1_regs;
static struct timer_list led_timer;
static struct proc_dir_entry *proc_entry;
static long period_ms = 1000;
static bool led_state;

static void led_set(bool on)
{
    u32 val = ioread32(gpio1_regs + GPIO_SWPORTA_DR);

    if (on)
        val |= HPS_LED_BIT;
    else
        val &= ~HPS_LED_BIT;

    iowrite32(val, gpio1_regs + GPIO_SWPORTA_DR);
}

static void led_timer_cb(struct timer_list *t)
{
    long half_period = READ_ONCE(period_ms) / 2;

    if (half_period < 10)
        half_period = 10;

    led_state = !led_state;
    led_set(led_state);

    mod_timer(&led_timer, jiffies + msecs_to_jiffies(half_period));
}

static ssize_t led_proc_read(struct file *file, char __user *buffer, size_t len, loff_t *offset)
{
    char buf[32];
    int n = scnprintf(buf, sizeof(buf), "%ld\n", READ_ONCE(period_ms));

    return simple_read_from_buffer(buffer, len, offset, buf, n);
}

static ssize_t led_proc_write(struct file *file, const char __user *buffer, size_t len, loff_t *offset)
{
    char kbuf[32];
    long val;
    size_t count = min(len, sizeof(kbuf) - 1);
    int ret;

    if (copy_from_user(kbuf, buffer, count))
        return -EFAULT;
    kbuf[count] = '\0';

    ret = kstrtol(kbuf, 10, &val);
    if (ret)
        return ret;

    if (val < 20 || val > 60000)
        return -EINVAL;

    WRITE_ONCE(period_ms, val);
    mod_timer(&led_timer, jiffies + msecs_to_jiffies(val / 2));

    pr_info("led_timer_proc: nouvelle periode = %ld ms\n", val);
    return len;
}

static const struct proc_ops led_proc_ops = {
    .proc_read = led_proc_read,
    .proc_write = led_proc_write,
};

static int __init led_timer_proc_init(void)
{
    u32 val;

    gpio1_regs = ioremap(GPIO1_BASE, GPIO1_SPAN);
    if (!gpio1_regs)
        return -ENOMEM;

    val = ioread32(gpio1_regs + GPIO_SWPORTA_DDR);
    iowrite32(val | HPS_LED_BIT, gpio1_regs + GPIO_SWPORTA_DDR);

    led_state = false;
    led_set(false);

    proc_entry = proc_create(proc_name, 0666, NULL, &led_proc_ops);
    if (!proc_entry) {
        iounmap(gpio1_regs);
        return -ENOMEM;
    }

    timer_setup(&led_timer, led_timer_cb, 0);
    mod_timer(&led_timer, jiffies + msecs_to_jiffies(READ_ONCE(period_ms) / 2));

    pr_info("led_timer_proc: charge (/proc/%s, periode=%ld ms)\n", proc_name, period_ms);
    return 0;
}

static void __exit led_timer_proc_exit(void)
{
    if (proc_entry)
        proc_remove(proc_entry);

    timer_delete_sync(&led_timer);

    if (gpio1_regs) {
        led_set(false);
        iounmap(gpio1_regs);
    }

    pr_info("led_timer_proc: decharge\n");
}

module_init(led_timer_proc_init);
module_exit(led_timer_proc_exit);
