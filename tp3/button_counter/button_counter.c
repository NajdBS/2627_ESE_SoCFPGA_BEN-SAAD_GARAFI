// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/interrupt.h>
#include <linux/io.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("ENSEA");
MODULE_DESCRIPTION("Compte les interruptions des boutons de la DE10-Nano");

// Offsets des registres du PIO Altera
#define PIO_DATA          0x0
#define PIO_IRQ_MASK      0x8
#define PIO_EDGE_CAPTURE  0xC

// Bits des boutons KEY0 et KEY1
#define BUTTONS_MASK      0x3

struct button_counter_dev {
    void __iomem *regs;
    unsigned int count;
};
static irqreturn_t button_irq_handler(int irq, void *dev_id)
{
    struct button_counter_dev *dev = dev_id;
    u32 edge;

    // Quels boutons ont déclenché l'interruption ?
    edge = ioread32(dev->regs + PIO_EDGE_CAPTURE);
    if (!(edge & BUTTONS_MASK))
        return IRQ_NONE;    // ce n'était pas pour nous

    // Acquitte l'interruption : écrire 1 dans un bit de edgecapture le remet à 0.
    // Sans cela, l'interruption se redéclencherait immédiatement et en boucle !
    iowrite32(edge, dev->regs + PIO_EDGE_CAPTURE);

    dev->count++;
    pr_info("button_counter: interruption n°%u (boutons : 0x%x)\n", dev->count, edge);

    return IRQ_HANDLED;
}
static int button_probe(struct platform_device *pdev)
{
    struct button_counter_dev *dev;
    int irq;
    int ret;

    dev = devm_kzalloc(&pdev->dev, sizeof(*dev), GFP_KERNEL);
    if (!dev)
        return -ENOMEM;

    // Registres : propriété "reg" du device-tree
    dev->regs = devm_platform_ioremap_resource(pdev, 0);
    if (IS_ERR(dev->regs))
        return PTR_ERR(dev->regs);

    // Interruption : propriété "interrupts" du device-tree.
    // Le noyau a déjà converti "SPI 41" en un numéro d'interruption Linux "virtuel".
    irq = platform_get_irq(pdev, 0);
    if (irq < 0)
        return irq;

    platform_set_drvdata(pdev, dev);

    // Met le matériel dans un état connu avant d'activer l'interruption :
    // aucune interruption activée, et on efface les éventuels événements en attente
    iowrite32(0, dev->regs + PIO_IRQ_MASK);
    iowrite32(BUTTONS_MASK, dev->regs + PIO_EDGE_CAPTURE);

    // Associe notre handler à l'interruption. "dev" sera repassé en paramètre "dev_id" du handler.
    // devm_ : l'interruption sera libérée automatiquement au retrait du driver.
    ret = devm_request_irq(&pdev->dev, irq, button_irq_handler, 0,
                           dev_name(&pdev->dev), dev);
    if (ret) {
        dev_err(&pdev->dev, "Impossible d'obtenir l'IRQ %d (%d)\n", irq, ret);
        return ret;
    }

    // Tout est prêt : on autorise les interruptions des 2 boutons au niveau du PIO
    iowrite32(BUTTONS_MASK, dev->regs + PIO_IRQ_MASK);

    dev_info(&pdev->dev, "probe OK, irq %d\n", irq);
    return 0;
}
static void button_remove(struct platform_device *pdev)
{
    struct button_counter_dev *dev = platform_get_drvdata(pdev);

    // On coupe les interruptions au niveau du matériel
    iowrite32(0, dev->regs + PIO_IRQ_MASK);

    dev_info(&pdev->dev, "remove : %u interruption(s) comptée(s)\n", dev->count);
}

static const struct of_device_id button_dt_ids[] = {
    { .compatible = "nca,button-counter" },
    { /* fin de table */ }
};
MODULE_DEVICE_TABLE(of, button_dt_ids);

static struct platform_driver button_platform = {
    .probe = button_probe,
    .remove = button_remove,
    .driver = {
        .name = "button-counter",
        .of_match_table = button_dt_ids,
    },
};

module_platform_driver(button_platform);
