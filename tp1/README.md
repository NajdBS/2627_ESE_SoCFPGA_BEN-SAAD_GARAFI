# TP1 : un système Linux construit depuis zéro

[Retour à la vue d'ensemble](../README.md)

**Objectif :** préparer tout ce qu'il faut pour démarrer la DE10-Nano sous Linux, puis l'écrire sur une carte SD.

## Ce qui est installé

| Élément | Version | Rôle |
|---|---|---|
| Compilateur croisé | arm-gnu-toolchain 15.2 | Compile sur le PC des programmes pour l'ARM |
| U-Boot | v2021.07 | Configure le FPGA, puis charge le noyau |
| Noyau | linux-socfpga 7.0 | Fait fonctionner le processeur et les périphériques |
| Système | Debian 13 « trixie », armhf | Fournit le shell, le réseau et les outils |

La carte SD contient trois partitions :

| Partition | Format | Contenu |
|:---:|---|---|
| 3 | Brut, type `a2` | `u-boot-with-spl.sfp` |
| 1 | FAT32 | `zImage`, device-tree, `soc_system.rbf`, [`extlinux.conf`](extlinux.conf) |
| 2 | ext4 | Système Debian |

## Résultat

La carte démarre seule, demande une connexion sur la liaison série et obtient une adresse IP par DHCP.

<p align="center">
  <img src="../docs/images/tp1_demarrage.png" width="700" alt="Connexion à la carte sous Debian 13, noyau 7.0, avec une adresse IP">
</p>
<p align="center"><em>Debian 13, noyau 7.0 compilé le 4 décembre, adresse <code>10.112.1.15</code> sur <code>end0</code>.</em></p>

## Réponses aux questions

1. **`wget`** télécharge un fichier à partir de son URL, en ligne de commande.
2. **`tar -xvf`** : `x` extrait l'archive, `v` affiche les fichiers traités, `f` indique que le nom de l'archive suit.
3. **`CROSS_COMPILE`** est une variable d'environnement. Elle contient le début commun du nom de tous les outils. Le tiret final permet de compléter ce nom : `${CROSS_COMPILE}gcc` devient `arm-none-linux-gnueabihf-gcc`.
4. **Adresse MAC aléatoire :** le serveur DHCP donnerait une nouvelle adresse IP à chaque démarrage. On ne retrouverait plus la carte en SSH, et deux cartes pourraient tirer la même adresse MAC.
5. **`-j 8`** lance jusqu'à 8 compilations en parallèle.
6. **Options du noyau :**
   - *Automatically append version information*, décochée : le nom de version reste `7.0.0+`, sans identifiant Git. Les modules compilés plus tard gardent la même version que le noyau.
   - *Overlay filesystem* : superpose un dossier modifiable à un dossier en lecture seule.
   - *Userspace-driven configuration filesystem* (configfs) : permet de créer et de régler des objets du noyau depuis de simples dossiers et fichiers.
7. **Debian** est une distribution Linux libre et communautaire. **`trixie`** est le nom de sa version 13.
8. **`chroot`** lance un shell dont la racine `/` devient le dossier `rootfs`. On configure ainsi le système de la carte depuis le PC.
9. **`debootstrap`** installe un système Debian minimal dans un dossier. La première étape télécharge les paquets, la seconde les configure pour l'ARM.
10. **`fstab`** liste les systèmes de fichiers à monter au démarrage. Ici, `/tmp` est en mémoire et `/` est sur la partition 2 de la carte SD.
11. **Une locale** regroupe la langue, l'encodage des caractères et les formats de date et de nombre. `en_US.UTF-8` signifie anglais américain, encodage UTF-8.
12. **Une partition** est une zone d'un disque que le système traite comme un disque séparé, avec son propre format.
13. **Une image** est un fichier qui contient la copie exacte d'un disque, partitions comprises. `dd` la recopie telle quelle sur la carte SD.
