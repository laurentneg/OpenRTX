# Suivi des modifications C62 (OpenRTX)

Fichier de reprise : ce qui a été demandé, ce qui est fait, ce qui reste à
tester. Mettre à jour à chaque essai sur la radio.

- Machine : Linux, dépôt `~/OpenRTX`, branche `c62_tetra_f4alt_spectrum_am`.
- Build : depuis `~`, `sudo docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/work openrtx-c62 c62-build -DC62_MBE=ON`
- Flash (radio en mode burn) :
  `sudo cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v --verify-all 0x100000 OpenRTX/build_c62/zephyr/dsp_firmware.bin 0x000000 OpenRTX/build_c62/zephyr/zephyr.bin`
- Console : `picocom -b 115200 /dev/ttyUSB0`

Règle : **ne pas toucher aux modes M17 et TETRA**, qui fonctionnent.

## État par mode

| Mode | État | Prochaine étape |
|------|------|-----------------|
| FM | OK | - |
| M17 | OK, ne pas modifier | - |
| TETRA | OK, ne pas modifier | - |
| AM | Correctif saturation + souffle compilé (7/12) | Test radio, voir ci-dessous |
| USB/LSB | Fonctionne, AFC modifiée par l'autre fil | Vérifier après fusion |
| NXDN | Régression : TX = bruit sur le poste de référence, RX muet | Pousser les fichiers manquants, puis isoler |
| C4FM | TX non reçu par le poste de test, audio RX problématique | À reprendre |
| D-STAR | Non fonctionnel | À reprendre |
| dPMR | Non testé | Premier test |

## AM

### Demandé

1. Saturation complète sur signaux forts (AGC/gain).
2. Petit souffle aigu sur signaux faibles (la voix reste compréhensible).

### Cause trouvée

1. L'AGC de la puce BK4819 était bloquée (REG_7E bit 15) et remplacée par
   une échelle de gain logicielle pilotée par le RSSI. Le RSSI baisse quand
   on baisse le gain, donc la boucle oscillait, et le pas le plus faible
   (-58 dB) laissait encore saturer le détecteur sur une porteuse forte.
2. Le filtre passe-bas audio AM (codec CSK6) était un simple 1er ordre à
   environ 3 kHz (6 dB/octave) : le souffle au-dessus de 3 kHz passait.

### Correctif (7/12/2026, non commité)

- `platform/drivers/baseband/BK4819.c/.h` : nouvelle fonction
  `bk4819_set_am_agc()`, reprise du firmware UV-K1/K5 custom qui marche en
  AM : AGC de la puce active (index 3), table 0x03BE/0x037B/0x027B/0x007A,
  REG_14 = 0x0000 (environ -93 dB, le gain le plus bas possible), seuils
  AGC REG_49 = 50/32 au lieu de 84/56. REG_49 est sauvé et restauré en
  sortie d'AM.
- `platform/drivers/baseband/radio_C62.cpp` : l'AM appelle
  `bk4819_set_am_agc()` ; boucle logicielle `radio_amAgcTick()` supprimée.
  USB/LSB inchangés (gain manuel fixe).
- `platform/drivers/audio/csk6_codec.c` : passe-bas AM remplacé par un
  Butterworth 4e ordre à 2,8 kHz (24 dB/octave).

### Tests à faire

1. Signal fort (émetteur proche ou générateur à -30 dBm et plus) : plus de
   saturation, audio propre, volume stable.
2. Signal faible (aviation lointaine) : souffle aigu nettement réduit, voix
   pas étouffée.
3. Passage AM -> FM -> AM : la FM reçoit normalement (gains restaurés).
4. USB/LSB : comportement identique à avant.
5. Spectre AM et double veille : pas de régression.

Résultat attendu : AM propre de -120 dBm à des signaux très forts, sans
saturation ni pompage.

Si le souffle reste gênant : baisser la coupure à 2,5 kHz
(`am_lp_coef` dans `csk6_codec.c`). Si la saturation revient : seuils
REG_49 plus bas (par ex. 40/24).

### Résultats

| Date | Test | Résultat |
|------|------|----------|
| | | |

## Modes numériques (autre fil : « Corriger les modes numériques C4FM et NXDN »)

Le 7/12 (après-midi), Laurent a poussé le travail Windows (commit
`68273360 Fixes on NXDN`), récupéré sous Linux par `git pull`. Le correctif
AM a été réappliqué par-dessus (4 fichiers, non commités).

**Problèmes du commit `68273360` (bloquants pour compiler) :**
- Fichiers neufs non ajoutés à git sur Windows, donc absents du dépôt :
  `openrtx/include/protocols/NXDN/nxdn_modem.h`,
  `openrtx/src/protocols/NXDN/nxdn_modem.c`,
  `openrtx/include/protocols/YSF/ysf.h`, `ysf_modem.h`,
  `openrtx/src/protocols/YSF/ysf.c`, `ysf_modem.c`,
  `openrtx/src/rtx/OpMode_YSF.cpp` (+ `.hpp`), `tests/unit/ysf_frame.cpp`.
  Sur Windows : `git status`, puis `git add` de ces fichiers, commit, push.
- Beaucoup de fichiers sont passés en fins de ligne CRLF (Windows). Sur
  Windows : `git config core.autocrlf input` avant le prochain commit.
  Les 4 fichiers AM ont été remis en LF sous Linux.
- Le binaire `build_c62/zephyr/zephyr.bin` présent est encore celui du
  correctif AM (compilé avant le pull) : il reste testable pour l'AM.

**Résolu le 7/12 au soir :** fichiers manquants poussés depuis Windows
(commit `b2224dc2 Fixes`, + `nxdn_modem_tables.inc`, `ysf_modem_tables.inc` ;
`OpMode_YSF.hpp` est dans `openrtx/include/rtx/`). Pull sous Linux, la C62
compile (`-DC62_MBE=ON`, FLASH 59 %, RAM 74 %) avec le correctif AM non
commité par-dessus. Les nouveaux fichiers sont encore en CRLF.

### NXDN

- TX : était presque bon (baisse cyclique). Depuis `68273360` : le poste
  de référence n'entend plus que du bruit.
- RX : marchait faiblement, depuis `68273360` plus rien sur le C62.
- Les états intermédiaires Windows ne sont pas dans git : le seul état
  antérieur connu est `f068c474`.
- Changements du commit `68273360` suspects (à vérifier quand les fichiers
  manquants seront poussés) :
  - nouveau modulateur/démodulateur `nxdn_modem.c` (`nx_soft`, actif à
    2400 sym/s) à la place de `fsk4_mod`/`fsk4_sync` ;
  - `mbe_codec.c` : nouvelle table de désentrelacement AMBE+2 en RX et
    AGC audio RX flottante ;
  - `dv_link.c` : file d'encodage TX (4 slots par superframe, silence
    quand le micro est en retard), file haut-parleur RX, en-tête VCALL
    FACCH1 ;
  - `fsk4.c` : déviation réglable (`fsk4_set_unit`), recherche de sync
    pas à pas de 1 au lieu de 4.
- Plan : compiler l'état actuel, puis une variante avec l'ancien
  chemin `fsk4` (forcer `nx_soft = 0`) pour isoler le modem.
- Attendu : TX stable décodé par le poste de test, RX audio propre.

### C4FM

- TX non reçu par le poste de test.
- Audio RX problématique.
- Attendu : TX décodé, RX audio propre.

### D-STAR

- Non fonctionnel. À diagnostiquer.

### dPMR

- Non testé.

### Résultats

| Date | Mode | Test | Résultat |
|------|------|------|----------|
| | | | |
