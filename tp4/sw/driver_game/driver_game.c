// SPDX-License-Identifier: GPL-2.0
#include <linux/atomic.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("ENSEA");
MODULE_DESCRIPTION("Driver jeu sprites + interruption frame pour DE10-Nano TP4");

#define REG_BG_COLOR    0x400
#define REG_COMMIT      0x404
#define REG_IRQ_ENABLE  0x408
#define REG_IRQ_ACK     0x40C
#define WRITABLE_END    (REG_COMMIT + 4)

struct game_dev {
    void __iomem *regs;
    wait_queue_head_t wq;
    atomic_t frame;
    struct miscdevice misc;
};

struct game_file {
    struct game_dev *dev;
    u32 last_seen;
};

static irqreturn_t frame_irq_handler(int irq, void *dev_id)
{
    struct game_dev *dev = dev_id;

    iowrite32(1, dev->regs + REG_IRQ_ACK);
    ioread32(dev->regs + REG_IRQ_ACK);
    atomic_inc(&dev->frame);
    wake_up_interruptible(&dev->wq);

    return IRQ_HANDLED;
}

static int game_open(struct inode *inode, struct file *file)
{
    struct game_dev *dev = container_of(file->private_data, struct game_dev, misc);
    struct game_file *gf = kzalloc(sizeof(*gf), GFP_KERNEL);

    if (!gf)
        return -ENOMEM;

    gf->dev = dev;
    gf->last_seen = atomic_read(&dev->frame);
    file->private_data = gf;
    return 0;
}

static int game_release(struct inode *inode, struct file *file)
{
    kfree(file->private_data);
    return 0;
}

static ssize_t game_read(struct file *file, char __user *buf, size_t len, loff_t *off)
{
    struct game_file *gf = file->private_data;
    struct game_dev *dev = gf->dev;
    u32 cur;

    if (len < sizeof(cur))
        return -EINVAL;

    if (atomic_read(&dev->frame) == gf->last_seen) {
        if (file->f_flags & O_NONBLOCK)
            return -EAGAIN;
        if (wait_event_interruptible(dev->wq, atomic_read(&dev->frame) != gf->last_seen))
            return -ERESTARTSYS;
    }

    cur = atomic_read(&dev->frame);
    gf->last_seen = cur;

    if (copy_to_user(buf, &cur, sizeof(cur)))
        return -EFAULT;

    return sizeof(cur);
}

static ssize_t game_write(struct file *file, const char __user *buf, size_t len, loff_t *off)
{
    struct game_file *gf = file->private_data;
    struct game_dev *dev = gf->dev;
    loff_t pos = *off;
    size_t i;
    u32 *kbuf;

    if (pos < 0 || (pos & 3) || (len & 3) || len == 0)
        return -EINVAL;

    if (pos >= WRITABLE_END || len > WRITABLE_END - pos)
        return -EINVAL;

    kbuf = kmalloc(len, GFP_KERNEL);
    if (!kbuf)
        return -ENOMEM;

    if (copy_from_user(kbuf, buf, len)) {
        kfree(kbuf);
        return -EFAULT;
    }

    for (i = 0; i < len / 4; i++)
        iowrite32(kbuf[i], dev->regs + pos + i * 4);

    kfree(kbuf);
    *off = pos + len;
    return len;
}

static __poll_t game_poll(struct file *file, poll_table *wait)
{
    struct game_file *gf = file->private_data;

    poll_wait(file, &gf->dev->wq, wait);
    return (atomic_read(&gf->dev->frame) != gf->last_seen) ? (EPOLLIN | EPOLLRDNORM) : 0;
}

static const struct file_operations game_fops = {
    .owner   = THIS_MODULE,
    .open    = game_open,
    .release = game_release,
    .read    = game_read,
    .write   = game_write,
    .poll    = game_poll,
};

static int game_probe(struct platform_device *pdev)
{
    struct game_dev *dev;
    int irq;
    int ret;

    dev = devm_kzalloc(&pdev->dev, sizeof(*dev), GFP_KERNEL);
    if (!dev)
        return -ENOMEM;

    dev->regs = devm_platform_ioremap_resource(pdev, 0);
    if (IS_ERR(dev->regs))
        return PTR_ERR(dev->regs);

    irq = platform_get_irq(pdev, 0);
    if (irq < 0)
        return irq;

    init_waitqueue_head(&dev->wq);
    atomic_set(&dev->frame, 0);
    platform_set_drvdata(pdev, dev);

    iowrite32(0, dev->regs + REG_IRQ_ENABLE);
    iowrite32(1, dev->regs + REG_IRQ_ACK);

    ret = devm_request_irq(&pdev->dev, irq, frame_irq_handler, 0,
                           dev_name(&pdev->dev), dev);
    if (ret) {
        dev_err(&pdev->dev, "Impossible d'obtenir l'IRQ %d (%d)\n", irq, ret);
        return ret;
    }

    iowrite32(1, dev->regs + REG_IRQ_ENABLE);

    dev->misc.minor = MISC_DYNAMIC_MINOR;
    dev->misc.name = "game";
    dev->misc.fops = &game_fops;

    ret = misc_register(&dev->misc);
    if (ret) {
        iowrite32(0, dev->regs + REG_IRQ_ENABLE);
        dev_err(&pdev->dev, "misc_register echoue (%d)\n", ret);
        return ret;
    }

    dev_info(&pdev->dev, "probe OK -> /dev/game (irq %d)\n", irq);
    return 0;
}

static void game_remove(struct platform_device *pdev)
{
    struct game_dev *dev = platform_get_drvdata(pdev);

    misc_deregister(&dev->misc);
    iowrite32(0, dev->regs + REG_IRQ_ENABLE);
    dev_info(&pdev->dev, "remove /dev/game\n");
}

static const struct of_device_id game_dt_ids[] = {
    { .compatible = "nca,sprites" },
    { /* fin */ }
};
MODULE_DEVICE_TABLE(of, game_dt_ids);

static struct platform_driver game_platform = {
    .probe  = game_probe,
    .remove = game_remove,
    .driver = {
        .name           = "custom-game",
        .of_match_table = game_dt_ids,
    },
};

module_platform_driver(game_platform);
