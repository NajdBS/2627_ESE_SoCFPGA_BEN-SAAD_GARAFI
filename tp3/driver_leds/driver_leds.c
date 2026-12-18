// SPDX-License-Identifier: GPL-2.0
/*
 * Driver pour l'IP custom_leds (DE10-Nano).
 * Adapté du tutoriel de zangman : https://github.com/zangman/de10-nano
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("ENSEA");
MODULE_DESCRIPTION("Driver Linux pour l'IP custom_leds de la DE10-Nano");
MODULE_VERSION("0.2");

// Une instance de cette structure est créée pour chaque IP custom_leds du système
struct custom_leds_dev {
    struct miscdevice miscdev;
    void __iomem *regs;
    u8 leds_value;
};

// Récupère la structure custom_leds_dev à partir du fichier ouvert.
//
// Le sous-système misc enregistre automatiquement le miscdevice dans
// file->private_data à l'ouverture du fichier. On utilise ensuite container_of
// pour remonter à la structure qui contient ce miscdevice (la nôtre).
// Plus d'infos sur container_of : http://linuxwell.com/2012/11/10/magical-container_of-macro/
static struct custom_leds_dev *file_to_leds(struct file *file)
{
    return container_of(file->private_data, struct custom_leds_dev, miscdev);
}

// Appelée à chaque read() sur /dev/custom_leds : renvoie la valeur courante, ex. "0xaa\n"
static ssize_t leds_read(struct file *file, char __user *buffer, size_t len, loff_t *offset)
{
    struct custom_leds_dev *dev = file_to_leds(file);
    char str[8];
    int n;

    n = scnprintf(str, sizeof(str), "0x%02x\n", dev->leds_value);

    // Gère len et offset : le 2e read() d'un "cat" renverra 0 (fin de fichier)
    return simple_read_from_buffer(buffer, len, offset, str, n);
}

// Appelée à chaque write() sur /dev/custom_leds : attend une valeur comme "0xAA" ou "170"
static ssize_t leds_write(struct file *file, const char __user *buffer, size_t len, loff_t *offset)
{
    struct custom_leds_dev *dev = file_to_leds(file);
    u8 value;
    int ret;

    // Convertit la chaîne écrite par l'utilisateur en entier (base 0 : décimal, 0x... hexa)
    // Le '\n' final ajouté par "echo" est accepté.
    ret = kstrtou8_from_user(buffer, len, 0, &value);
    if (ret)
        return ret;

    dev->leds_value = value;
    iowrite32(dev->leds_value, dev->regs);

    // On a consommé tous les octets envoyés par l'utilisateur
    return len;
}

// Les opérations possibles sur le fichier /dev/custom_leds
static const struct file_operations custom_leds_fops = {
    .owner = THIS_MODULE,
    .read = leds_read,
    .write = leds_write,
};

// Appelée quand le noyau trouve un device compatible avec notre driver
// (ici : une seule fois, pour l'unique IP custom_leds)
static int leds_probe(struct platform_device *pdev)
{
    struct custom_leds_dev *dev;
    int ret;

    dev_info(&pdev->dev, "leds_probe\n");

    // Structure contenant les informations propres à ce device
    dev = devm_kzalloc(&pdev->dev, sizeof(*dev), GFP_KERNEL);
    if (!dev)
        return -ENOMEM;

    // Demande la réservation de la 1re zone mémoire du nœud device-tree (propriété "reg")
    // et la mappe dans l'espace d'adressage du noyau. Libéré automatiquement (devm_).
    dev->regs = devm_platform_ioremap_resource(pdev, 0);
    if (IS_ERR(dev->regs))
        return PTR_ERR(dev->regs);

    // Allume les LEDs (registre 0 de l'IP)
    dev->leds_value = 0xFF;
    iowrite32(dev->leds_value, dev->regs);

    // Mémorise notre structure dans le platform_device, pour la retrouver dans remove()
    platform_set_drvdata(pdev, dev);

    // Crée le fichier /dev/custom_leds. À faire en dernier : dès cet appel, l'utilisateur
    // peut ouvrir le fichier.
    dev->miscdev.minor = MISC_DYNAMIC_MINOR;
    dev->miscdev.name = "custom_leds";
    dev->miscdev.fops = &custom_leds_fops;

    ret = misc_register(&dev->miscdev);
    if (ret) {
        dev_err(&pdev->dev, "Impossible d'enregistrer le misc device (%d)\n", ret);
        return ret;
    }

    return 0;
}

// Appelée quand un device géré par ce driver disparaît, et pour chaque device
// quand le driver est déchargé (rmmod)
static void leds_remove(struct platform_device *pdev)
{
    struct custom_leds_dev *dev = platform_get_drvdata(pdev);

    dev_info(&pdev->dev, "leds_remove\n");

    // Éteint les LEDs
    iowrite32(0x00, dev->regs);

    // Supprime le fichier /dev/custom_leds
    misc_deregister(&dev->miscdev);
}

// Liste des devices du device-tree gérés par ce driver (propriété "compatible")
static const struct of_device_id custom_leds_dt_ids[] = {
    { .compatible = "nca,custom-leds" },
    { /* fin de table */ }
};
MODULE_DEVICE_TABLE(of, custom_leds_dt_ids);

static struct platform_driver leds_platform = {
    .probe = leds_probe,
    .remove = leds_remove,
    .driver = {
        .name = "custom-leds",
        .of_match_table = custom_leds_dt_ids,
    },
};

// Macro qui génère les fonctions init/exit du module : elles se contentent
// d'enregistrer/désenregistrer le driver sur le bus "platform".
module_platform_driver(leds_platform);
