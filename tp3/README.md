# TP3 : une IP dans le FPGA, son driver dans Linux

[Retour à la vue d'ensemble](../README.md)

**Objectif :** ajouter notre propre périphérique dans le FPGA, puis l'utiliser depuis Linux comme un fichier.

## 1. Configurer le FPGA depuis Linux

[`blink.vhd`](blink/blink.vhd) fait défiler une LED. Le fichier compilé est converti en `.rbf` et copié sur la partition FAT sous le nom `soc_system.rbf`. U-Boot le charge dans le FPGA à chaque démarrage.

## 2. L'IP `custom_leds` et son driver

[`custom_leds.vhd`](custom_leds/custom_leds.vhd) est un registre de 8 bits sur le bus Avalon. Il est d'abord testé sans driver, avec [`blink_leds.c`](hps_fpga/blink_leds.c) et `/dev/mem`.

<p align="center">
  <img src="../docs/images/tp3_bridges_blink.png" width="700" alt="Les quatre bridges activés et le test blink_leds">
</p>
<p align="center"><em>Les quatre bridges entre HPS et FPGA sont actifs, et le programme écrit dans l'IP.</em></p>

[`driver_leds.c`](driver_leds/driver_leds.c) crée ensuite `/dev/custom_leds`. Le device-tree lui donne l'adresse de l'IP.

<p align="center">
  <img src="../docs/images/tp3_driver_leds.png" width="820" alt="Écriture et lecture dans /dev/custom_leds">
</p>
<p align="center"><em>Les valeurs écrites sont relues : <code>0xAA</code>, puis <code>85</code> qui vaut <code>0x55</code>.</em></p>

Sur la carte, le bit *i* du registre commande `LED[i+1]`, car `LED[0]` est réservée au compteur du GHRD.

## 3. Les interruptions des boutons

[`button_counter.c`](button_counter/button_counter.c) compte les appuis sur KEY0 et KEY1. Le signal suit ce chemin :

```text
bouton → anti-rebond → button_pio → contrôleur d'interruptions → handler du module
```

<p align="center">
  <img src="../docs/images/tp3_interruptions.png" width="700" alt="Compteur du module et ligne correspondante de /proc/interrupts">
</p>
<p align="center"><em>Premier chargement : 7 interruptions. Second chargement : 3. Le noyau en compte bien 10.</em></p>

L'interruption 41 du device-tree est la ligne 73 du contrôleur (32 + 41). Linux lui donne ici le numéro 49.

## Réponses aux questions

**Configuration du FPGA et des bridges**

1. **Définition des `fpga_bridgeX` :** dans `socfpga.dtsi`, avec `status = "disabled"`. Notre `.dts` les active.
2. **Clignotement de la LED 0 :** dans `DE10_NANO_SoC_GHRD.v`. Un compteur à 50 MHz inverse `led_level` toutes les 0,5 s, et `LED[0]` recopie ce signal.

**Description de `button_pio`**

3. **Adresse et interruption :** `0xFF205000` et interruption 41.
4. **Connexion de la sortie `irq` :** à la ligne 1 de `f2h_irq0`, d'où le numéro 40 + 1 = 41.
5. **`reg = <0xff205000 0x10>` :** l'adresse de base, puis la taille de 16 octets, soit quatre registres de 32 bits. `soc_system.dts` donne une position relative au bridge : `0xFF200000` + `0x5000` donne la même adresse.
6. **Pas de `altr,pio-1.0` :** cette chaîne est déjà prise par le driver `gpio-altera` du noyau. Il se lierait au périphérique à la place de notre module.

**Interruptions**

7. **Comparaison avec `/proc/interrupts` :** les deux compteurs avancent ensemble pendant un chargement. Le noyau compte depuis le démarrage, alors que notre compteur repart de zéro à chaque `insmod` : 7 + 3 = 10.
8. **Plusieurs interruptions pour un appui :** le contact mécanique rebondit et crée plusieurs fronts. En matériel, on filtre le signal, comme le module `debounce` de 1 ms du GHRD. En logiciel, on ignore les interruptions trop proches de la précédente.
9. **Sans acquittement de `edgecapture` :** la ligne reste active et le handler est rappelé sans fin. La carte se fige.
10. **Le numéro 41 est absent du driver :** `platform_get_irq()` le lit dans le device-tree. Sur l'IRQ n° 3, il suffirait d'écrire `interrupts = <0 43 4>`, sans recompiler le driver.
11. **Affichage dans `remove` :** le compteur appartient à un périphérique précis. `remove` est appelée pour ce périphérique, alors que `exit` ne concerne que le module et n'a pas accès à cette donnée.
