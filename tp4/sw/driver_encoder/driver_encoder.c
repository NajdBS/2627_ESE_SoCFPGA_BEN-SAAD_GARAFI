// SPDX-License-Identifier: GPL-2.0
#include <linux/fs.h>
#include <linux/idr.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("ENSEA");
MODULE_DESCRIPTION("Driver reentrant pour 2 encodeurs Avalon-MM (DE10-Nano TP4)");

static DEFINE_IDA(encoder_ida);

struct encoder_dev {
    struct miscdevice miscdev;
    void __iomem *regs;
    int id;
    char name[16];
};

static struct encoder_dev *file_to_encoder(struct file *file)
{
    return container_of(file->private_data, struct encoder_dev, miscdev);
}

static ssize_t encoder_read(struct file *file, char __user *buffer, size_t len, loff_t *offset)
{
    struct encoder_dev *dev = file_to_encoder(file);
    char str[16];
    s32 delta;
    int n;

    if (*offset > 0)
        return 0;

    delta = (s32)ioread32(dev->regs);
    n = scnprintf(str, sizeof(str), "%d\n", delta);

    return simple_read_from_buffer(buffer, len, offset, str, n);
}

static const struct file_operations encoder_fops = {
    .owner = THIS_MODULE,
    .read = encoder_read,
};

static int encoder_probe(struct platform_device *pdev)
{
    struct encoder_dev *dev;
    int ret;

    dev = devm_kzalloc(&pdev->dev, sizeof(*dev), GFP_KERNEL);
    if (!dev)
        return -ENOMEM;

    dev->regs = devm_platform_ioremap_resource(pdev, 0);
    if (IS_ERR(dev->regs))
        return PTR_ERR(dev->regs);

    dev->id = ida_alloc(&encoder_ida, GFP_KERNEL);
    if (dev->id < 0)
        return dev->id;

    snprintf(dev->name, sizeof(dev->name), "encoder%d", dev->id);

    dev->miscdev.minor = MISC_DYNAMIC_MINOR;
    dev->miscdev.name = dev->name;
    dev->miscdev.fops = &encoder_fops;

    platform_set_drvdata(pdev, dev);

    ret = misc_register(&dev->miscdev);
    if (ret) {
        ida_free(&encoder_ida, dev->id);
        return ret;
    }

    dev_info(&pdev->dev, "probe OK -> /dev/%s\n", dev->name);
    return 0;
}

static void encoder_remove(struct platform_device *pdev)
{
    struct encoder_dev *dev = platform_get_drvdata(pdev);

    misc_deregister(&dev->miscdev);
    ida_free(&encoder_ida, dev->id);
    dev_info(&pdev->dev, "remove /dev/%s\n", dev->name);
}

static const struct of_device_id encoder_dt_ids[] = {
    { .compatible = "nca,encoder" },
    { /* fin */ }
};
MODULE_DEVICE_TABLE(of, encoder_dt_ids);

static struct platform_driver encoder_platform = {
    .probe = encoder_probe,
    .remove = encoder_remove,
    .driver = {
        .name = "custom-encoder",
        .of_match_table = encoder_dt_ids,
    },
};

module_platform_driver(encoder_platform);
