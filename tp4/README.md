# TP4 : un casse-briques à deux joueurs

[Retour à la vue d'ensemble](../README.md)

**Objectif :** réunir les TP précédents dans un jeu complet, avec deux encodeurs en entrée et une image HDMI en sortie.

## Le jeu

<p align="center">
  <img src="../docs/gif/partie.gif" width="700" alt="Une partie complète de casse-briques à deux joueurs">
</p>

- Chaque joueur déplace sa raquette avec un encodeur.
- Une brique rapporte 10 points, une brique jaune 15.
- Les briques jaunes tirent des lasers. Être touché, ou manquer la balle, coûte une vie.
- À 150 points, un joueur reçoit le Minigun : 4 secondes de tirs automatiques, une seule fois par partie.
- La partie se termine à la fin du temps, quand un joueur n'a plus de vie ou quand toutes les briques sont cassées.

Le menu de départ règle les noms, la durée (15 à 300 s), les vies (1 à 5) et la vitesse (3 niveaux).

<p align="center">
  <img src="../docs/images/tp4_menu.png" width="428" alt="Menu du jeu avec les noms, la durée, les vies et la vitesse">
</p>
<p align="center"><em>Le menu avant la partie : ici, la vitesse vient de passer à Rapide.</em></p>

## Étape 1 : les encodeurs

[`encoder_avalon.vhd`](hw/encoder_avalon/encoder_avalon.vhd) renvoie le déplacement depuis la dernière lecture, puis repart de zéro. Un seul driver, [`driver_encoder.c`](sw/driver_encoder/driver_encoder.c), gère les deux encodeurs : Linux appelle `probe` pour chacun, et chaque instance a ses propres données.

<p align="center">
  <img src="../docs/images/tp4_encodeurs.png" width="700" alt="Deux encodeurs détectés et lus par le driver">
</p>
<p align="center"><em>Un driver, deux périphériques. Les valeurs lues suivent la rotation, dans les deux sens.</em></p>

L'IP est réglée avec `readWaitTime = 0`. Avec un cycle d'attente, la lecture durerait deux cycles et le compteur serait remis à zéro avant d'être lu.

## Étape 2 : l'image HDMI

La PLL produit l'horloge pixel à partir des 50 MHz de la carte. Une image compte 1650 × 750 points, dont 1280 × 720 visibles. À 74,24 MHz, cela donne 59,99 images par seconde.

[`adv7513_config.vhd`](hw/hdmi/adv7513_config.vhd) configure le circuit HDMI par I²C. La chaîne vidéo est validée seule avec une mire, [`hdmi_standalone.vhd`](hw/hdmi/hdmi_standalone.vhd), avant d'ajouter le jeu.

<p align="center">
  <img src="../docs/images/tp4_mire.png" width="700" alt="Mire HDMI avec huit barres de couleur et un dégradé">
</p>
<p align="center"><em>Mire 720p : les huit barres et le dégradé vérifient les couleurs.</em></p>

## Étape 3 : l'IP sprites

[`sprites_avalon.vhd`](hw/sprites/sprites_avalon.vhd) affiche jusqu'à 64 rectangles de couleur. Chaque sprite occupe quatre mots de 32 bits.

| Décalage | Contenu |
|---|---|
| `16 × n` | Position du sprite *n* : X (bits 11 à 0), Y (bits 27 à 16) |
| `16 × n + 4` | Taille : largeur et hauteur. Une taille nulle cache le sprite |
| `16 × n + 8` | Couleur RGB sur 24 bits |
| `0x400` | Couleur du fond |
| `0x404` | `COMMIT` : applique les changements à l'image suivante |
| `0x408` | Activation de l'interruption |
| `0x40C` | Acquittement de l'interruption |

Le pixel est calculé en trois étapes, une par cycle d'horloge : comparaison avec les 64 sprites en parallèle, réduction à 8 groupes, puis choix final. Les signaux de synchronisation sont retardés d'autant. Quand deux sprites se superposent, le plus petit numéro passe devant.

## Étape 4 : le driver et le jeu

- [`driver_game.c`](sw/driver_game/driver_game.c) bloque `read()` jusqu'à l'interruption de l'image suivante. Chaque programme qui ouvre `/dev/game` a son propre suivi, donc deux lecteurs ne se volent pas d'images.
- `write()` donne accès aux sprites, au fond et à `COMMIT`. Les registres d'interruption restent réservés au driver.
- [`breakout.c`](sw/driver_game/breakout.c) utilise les 64 sprites. Il réécrit les 17 sprites mobiles à chaque image, et les autres seulement quand ils changent.
- Le numéro d'image renvoyé par `read()` permet au jeu de compter les images manquées.

<p align="center">
  <img src="../docs/images/tp4_resultats.png" width="528" alt="Tableau des résultats affiché dans le terminal en fin de partie">
</p>
<p align="center"><em>Fin d'une partie : aucune image manquée. <code>433986</code> est le numéro de la dernière image depuis le chargement du driver.</em></p>

Entre deux fins de partie filmées, ce numéro passe de 433986 à 434849 : 863 images en 14,4 s. Le jeu tourne donc bien à 60 images par seconde.
