# Questions de la séance

[Retour à la vue d'ensemble](README.md)

## Communication entre le processeur et le FPGA

**1. Comment le processeur communique-t-il avec le FPGA ?**
Par le bridge lightweight HPS→FPGA, une fenêtre d'adresses qui commence à `0xFF200000`. Chaque IP Avalon y a ses registres : `custom_leds` à `+0x0`, les encodeurs à `+0x10` et `+0x20`, `button_pio` à `+0x5000`, les sprites à `+0x10000`. Le driver projette cette zone avec `devm_platform_ioremap_resource`, puis lit et écrit avec `ioread32` et `iowrite32`.

**2. Et du FPGA vers le processeur ?**
Par interruption. Les sorties `irq` des IP arrivent sur le bus `f2h_irq0`, dont la ligne n devient l'interruption SPI 40 + n : `button_pio` est sur la ligne 1 (SPI 41), les sprites sur la ligne 3 (SPI 43).

**3. Comment Linux connaît-il l'adresse et l'interruption d'une IP ?**
Par le device-tree. Chaque nœud donne `reg` (adresse et taille) et `interrupts`, et sa chaîne `compatible` (par exemple `nca,sprites`) choisit le driver. Le driver lit ces valeurs dans `probe` : aucune adresse n'est écrite dans son code. Le device-tree ouvre aussi les 4 bridges au démarrage (`bridge-enable = <1>`).

**4. Quelle différence entre `mmap` sur `/dev/mem` et un driver ?**
Avec `/dev/mem`, un programme lancé en root écrit directement aux adresses physiques, sans contrôle et sans interruption : c'est pratique pour tester une IP. Le driver cache le matériel derrière un fichier (`/dev/custom_leds`, `/dev/game`), prend l'adresse dans le device-tree et gère les interruptions.

## Où sont gardés les paramètres ?

**5. Où sont gardés les réglages du jeu ?**
Dans la mémoire du programme `breakout`, dans une structure `cfg`. Les valeurs par défaut sont dans le code : `JOUEUR1`, `JOUEUR2`, 60 s, 3 vies, vitesse normale. Rien n'est écrit sur la carte SD : à chaque lancement, on repart des valeurs par défaut.

**6. Où sont gardés la position, la taille et la couleur des sprites ?**
Dans les registres de l'IP `sprites_avalon`, dans le FPGA : 4 mots de 32 bits par sprite (position, taille, couleur, un mot réservé), plus la couleur du fond. Le jeu les écrit avec `pwrite()` sur `/dev/game` : la position dans le fichier est l'adresse du registre.

**7. Où est gardée la période de la LED du TP2 ?**
Dans une variable du module noyau, `period_ms`, qui vaut 1000 ms au chargement. On la change en écrivant dans le fichier `/proc` du module. Elle disparaît quand on décharge le module.

**8. Où sont le bitstream et le device-tree au démarrage ?**
Sur la partition FAT de la carte SD, avec `zImage`. U-Boot charge `soc_system.rbf` dans le FPGA, puis lance le noyau avec le `.dtb` indiqué dans `extlinux.conf`.

## Sprites et image

**9. Comment l'IP dessine-t-elle les sprites sans mémoire d'image ?**
Elle calcule chaque pixel au moment où il part vers l'écran. Elle compare sa position aux 64 rectangles en parallèle et prend la couleur du sprite de plus petit numéro qui le contient, sinon celle du fond. Le calcul se fait en 3 étages de pipeline, et les signaux de synchronisation sont retardés d'autant.

**10. À quoi servent les registres ombre ?**
Le jeu écrit dans des registres ombre. Après `COMMIT`, l'IP les recopie tous d'un coup au début du blanking vertical. L'écran n'affiche donc jamais une image à moitié mise à jour.

**11. Comment passe-t-on de l'horloge du bus à l'horloge pixel ?**
Le bus tourne à 50 MHz, la vidéo à 74,24 MHz. Les demandes (`COMMIT`, nouvelle image) changent de domaine par un signal qui bascule, recopié par 3 bascules en série contre la métastabilité. Les registres ombre ne sont recopiés qu'au commit, quand le jeu attend dans `read()` et ne les modifie pas.

**12. Pourquoi une interruption à chaque image ?**
Pour caler le jeu sur l'écran. `read()` sur `/dev/game` bloque jusqu'à l'interruption suivante et renvoie le numéro d'image : le jeu fait un calcul par image, sans attente active. Si le numéro saute, il compte une image manquée.

## Encodeurs et HDMI

**13. Comment les encodeurs sont-ils lus ?**
`encoder_avalon` décode les signaux A et B en quadrature, avec un anti-rebond de 1 ms, et additionne les pas. Une lecture renvoie le déplacement depuis la lecture précédente, puis le remet à zéro. Un seul driver gère les deux encodeurs : `probe` est appelé une fois par nœud du device-tree, d'où `/dev/encoder0` et `/dev/encoder1`.

**14. Qui configure le circuit HDMI ?**
Le FPGA lui-même : `adv7513_config` envoie la configuration de l'ADV7513 par I²C après le reset, sans Linux. La PLL `pll_hdmi` fabrique l'horloge pixel de 74,24 MHz à partir des 50 MHz de la carte.
