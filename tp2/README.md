# TP2 : piloter une LED, du fichier au module noyau

[Retour à la vue d'ensemble](../README.md)

**Objectif :** faire clignoter la LED du HPS de quatre façons, en s'approchant du matériel à chaque étape.

| Fichier | Où s'exécute-t-il ? | Méthode |
|---|---|---|
| [`blink_sysfs.c`](blink_sysfs.c) | Espace utilisateur | Écrit dans `/sys/class/leds/hps_led0/brightness` |
| [`blink_mmap.c`](blink_mmap.c) | Espace utilisateur | Accède au registre du GPIO avec `mmap()` sur `/dev/mem` |
| [`led_on_off.c`](led_on_off.c) | Noyau | Allume la LED au chargement du module, l'éteint au déchargement |
| [`led_timer_proc.c`](led_timer_proc.c) | Noyau | Clignote avec un timer, période réglable dans `/proc` |

Le nom du fichier `/proc` est un paramètre du module. La période est en millisecondes, entre 20 et 60 000 : toute autre valeur est refusée.

## Résultat

<p align="center">
  <img src="../docs/images/tp2_led.png" width="700" alt="Exécution des deux programmes et des deux modules sur la carte">
</p>
<p align="center"><em>Les deux programmes, puis les deux modules. La période passe de 1000 à 200 ms en écrivant dans <code>/proc/ma_led</code>.</em></p>

<p align="center">
  <img src="../docs/gif/tp2_led.gif" width="480" alt="La LED du HPS clignote à trois vitesses différentes">
</p>
<p align="center"><em>La LED du HPS change de vitesse quand on écrit une nouvelle période dans <code>/proc</code> (deux extraits de la même vidéo).</em></p>

Avant les essais, `echo none > /sys/class/leds/hps_led0/trigger` libère la LED. Sinon, le noyau continue à la faire clignoter lui-même.

Pour compiler, avec les variables `ARCH`, `CROSS_COMPILE` et `KERNEL_SOURCE` de la [vue d'ensemble](../README.md#lancer-le-jeu) :

```bash
make -C tp2          # les deux modules
make -C tp2 user     # les deux programmes
```

## Réponses aux questions

1. **Port de la LED :** `portb`, le port du contrôleur `gpio1`.
2. **Broche :** la 24, d'après `gpios = <&portb 24 0>`. C'est la broche `HPS_GPIO53`.
3. **Inclusion de `socfpga.dtsi` :** le `.dts` de la carte inclut `socfpga_cyclone5.dtsi`, qui inclut lui-même `socfpga.dtsi`.
4. **Adresse du port :** `0xFF709000`. La LED est le bit 24 du registre de données (`+0x00`), et sa direction se règle dans le registre `+0x04`.
5. **`ioremap`** demande `#include <linux/io.h>`.
