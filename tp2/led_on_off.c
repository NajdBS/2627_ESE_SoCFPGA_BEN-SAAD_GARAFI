// SPDX-License-Identifier: GPL-2.0
#include <linux/init.h>
#include <linux/io.h>
#include <linux/module.h>

#define GPIO1_BASE       0xFF709000UL
#define GPIO1_SPAN       0x1000UL
#define GPIO_SWPORTA_DR  0x00
#define GPIO_SWPORTA_DDR 0x04
#define HPS_LED_BIT      BIT(24)

MODULE_LICENSE("GPL");
MODULE_AUTHOR("ENSEA");
MODULE_DESCRIPTION("TP2 - Allume la LED HPS au chargement et l'eteint au dechargement");

static void __iomem *gpio1_regs;

static int __init led_on_off_init(void)
{
    u32 val;

    gpio1_regs = ioremap(GPIO1_BASE, GPIO1_SPAN);
    if (!gpio1_regs)
        return -ENOMEM;

    val = ioread32(gpio1_regs + GPIO_SWPORTA_DDR);
    iowrite32(val | HPS_LED_BIT, gpio1_regs + GPIO_SWPORTA_DDR);

    val = ioread32(gpio1_regs + GPIO_SWPORTA_DR);
    iowrite32(val | HPS_LED_BIT, gpio1_regs + GPIO_SWPORTA_DR);

    pr_info("led_on_off: HPS LED ON\n");
    return 0;
}

static void __exit led_on_off_exit(void)
{
    u32 val;

    if (gpio1_regs) {
        val = ioread32(gpio1_regs + GPIO_SWPORTA_DR);
        iowrite32(val & ~HPS_LED_BIT, gpio1_regs + GPIO_SWPORTA_DR);
        iounmap(gpio1_regs);
    }

    pr_info("led_on_off: HPS LED OFF\n");
}

module_init(led_on_off_init);
module_exit(led_on_off_exit);
