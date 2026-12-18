# SoC-FPGA sur DE10-Nano

**D'une carte SD vide à un jeu à deux joueurs en HDMI : Linux embarqué, IP VHDL et drivers noyau.**

<p align="center">
  <img src="docs/gif/partie.gif" width="820" alt="Une partie complète de casse-briques à deux joueurs, jusqu'au GAME OVER">
</p>
<p align="center"><em>Une partie complète, enregistrée sur la sortie HDMI de la carte.</em></p>

Le FPGA dessine l'image et lit les encodeurs. Linux fait tourner le jeu. Nos drivers noyau relient les deux au rythme de l'écran, avec une interruption par image.

| Image | Dessinés par le FPGA | Horloge pixel | Rythme mesuré | Images manquées |
|:---:|:---:|:---:|:---:|:---:|
| **1280 × 720** | **64 sprites** | **74,24 MHz** | **60 images/s** | **0** |

## Les quatre TP

**Les quatre TP sont terminés et testés sur la carte**, jusqu'au jeu complet du TP4.

| TP | Ce qui a été réalisé | Compte-rendu |
|:---:|---|:---:|
| **1** | U-Boot et Linux 7.0 compilés, Debian 13 installée, carte accessible par UART et SSH | [Lire](tp1/README.md) |
| **2** | LED du HPS pilotée par un programme, puis par un module noyau réglable dans `/proc` | [Lire](tp2/README.md) |
| **3** | IP Avalon `custom_leds` avec son driver Linux, interruptions des boutons | [Lire](tp3/README.md) |
| **4** | Casse-briques à deux joueurs : IP vidéo, drivers et jeu | [Lire](tp4/README.md) |

Chaque compte-rendu contient les résultats obtenus sur la carte et les réponses aux questions du sujet.

Les questions posées pendant les séances, avec nos réponses, sont dans [questions.md](questions.md).

## Matériel

<p align="center">
  <img src="docs/images/carte.jpg" width="820" alt="Carte DE10-Nano et carte d'extension TELECRAN avec leurs connexions">
</p>
<p align="center"><em>DE10-Nano (en bleu, Cyclone V SoC) et carte d'extension TELECRAN (en rouge).</em></p>

## Architecture

```mermaid
flowchart TB
    ROT(["2 encodeurs"])
    subgraph FPGA["FPGA"]
        ENC["encoder_avalon × 2"]
        SPR["sprites_avalon<br/>64 rectangles"]
        CFG["adv7513_config"]
    end
    subgraph HPS["Processeur ARM sous Linux"]
        DE["driver_encoder"]
        JEU["breakout, le jeu"]
        DG["driver_game"]
    end
    HDMI(["Circuit HDMI ADV7513"])

    ROT --> ENC
    ENC -->|"déplacement"| DE
    DE -->|"/dev/encoder0 et 1"| JEU
    JEU <-->|"/dev/game"| DG
    DG -->|"sprites"| SPR
    SPR -->|"interruption"| DG
    SPR -->|"pixels"| HDMI
    CFG -->|"I²C"| HDMI
```

Les IP sont reliées au processeur par le bridge *lightweight*, à partir de l'adresse `0xFF200000`.

| Adresse | Taille | IP | Interruption | Driver | Accès depuis Linux |
|---|---|---|:---:|---|---|
| `0xFF200000` | `0x8` | `custom_leds` | | `driver_leds` | `/dev/custom_leds` |
| `0xFF200010` | `0x4` | `encoder_avalon` n° 0 | | `driver_encoder` | `/dev/encoder0` |
| `0xFF200020` | `0x4` | `encoder_avalon` n° 1 | | `driver_encoder` | `/dev/encoder1` |
| `0xFF205000` | `0x10` | `button_pio` | SPI 41 | `button_counter` | `dmesg` |
| `0xFF210000` | `0x800` | `sprites_avalon` | SPI 43 | `driver_game` | `/dev/game` |

## Une image du jeu, étape par étape

```mermaid
sequenceDiagram
    participant J as breakout (jeu)
    participant D as driver_game (noyau)
    participant F as sprites_avalon (FPGA)
    J->>D: read() : attend la prochaine image
    F->>D: interruption en fin d'image
    D->>F: acquittement
    D-->>J: read() rend la main
    J->>J: encodeurs, balle, collisions
    J->>D: write() des sprites, puis COMMIT
    D->>F: registres ombre
    Note over F: affichés à l'image suivante
```

Trois choix rendent l'affichage fluide et stable :

- **Double buffer.** Le jeu écrit dans des registres ombre. Le FPGA les recopie tous ensemble entre deux images, donc on ne voit jamais une image à moitié mise à jour.
- **Deux horloges bien séparées.** Le bus est à 50 MHz et la vidéo à 74,24 MHz. Les échanges passent par des signaux à bascule et des synchroniseurs à trois étages.
- **Attente par interruption.** Le jeu dort dans `read()` jusqu'à l'image suivante. Il ne consomme pas de temps processeur pour attendre.

Le détail des registres est dans le [compte-rendu du TP4](tp4/README.md).

## Lancer le jeu

Sur le PC, avec la chaîne de compilation et le noyau du TP1 dans `~/emb` :

```bash
export PATH=$PATH:~/emb/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-linux-gnueabihf/bin
export ARCH=arm CROSS_COMPILE=arm-none-linux-gnueabihf-
export KERNEL_SOURCE=~/emb/linux-socfpga

make -C tp4/sw/driver_encoder
make -C tp4/sw/driver_game all user
scp tp4/sw/driver_encoder/driver_encoder.ko tp4/sw/driver_game/driver_game.ko \
    tp4/sw/driver_game/breakout root@<adresse-ip>:~
```

Sur la carte, démarrée avec notre bitstream et notre device-tree :

```bash
insmod driver_encoder.ko
insmod driver_game.ko
./breakout
```

## Organisation du dépôt

```text
├── README.md      vue d'ensemble
├── questions.md   questions des séances
├── docs/          images et GIF
├── tp1/           configuration de démarrage
├── tp2/           LED du HPS : 2 programmes et 2 modules
├── tp3/           blink, custom_leds, driver_leds, button_counter
└── tp4/
    ├── hw/        IP VHDL, PLL et top-level
    ├── sw/        driver_encoder, driver_game et le jeu
    └── *.dts      device-tree final des TP3 et TP4
```

Le noyau, U-Boot et la chaîne de compilation restent en local, car ils sont trop volumineux pour GitHub. Le projet Quartus part du GHRD de Terasic : `tp4/hw` contient nos IP et les fichiers modifiés.

## Origine du code

- **Fourni par les sujets :** `blink`, `blink_leds`, `custom_leds`, `driver_leds`, `button_counter`, `encoder_avalon`, `hdmi_generator` et `adv7513_config`.
- **Développé pour ces TP :** les programmes et modules du TP2, `sprites_avalon`, la mire HDMI, le maître I²C, `driver_encoder`, `driver_game` (à partir de l'annexe du TP4) et le jeu `breakout`.
