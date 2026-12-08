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
| AM | **Validé par Laurent (8/12)**, commit `e8b81498` | Gelé : ne plus modifier sans demande expresse |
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
| 8/12/2026 | Signaux forts et faibles | OK, fonctionne comme attendu (validé par Laurent) |

**AM gelé** : aucune modification du code AM (AGC BK4819, passe-bas
`am_lowpass`, chemin AM de `radio_C62.cpp`) sans demande expresse de
Laurent.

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
| 7/12 | DMR | Dump baseband C62 en mode M17 (`c62_bbdump.py`), `dsd-fme -fs` sur `dmr_burst001.wav` | 1 seule sync (+DMR MS/DM MODE), LC FEC ERR, 55 erreurs audio : signal vu mais très dégradé |
| 7/12 | NXDN | Idem, `nxdn_burst000.wav` | Lancé par erreur avec `-fs` (DMR) : à refaire avec `-fi` |
| 7/12 | C4FM | Idem, `ysf_burst000.wav` | Lancé par erreur avec `-fs` (DMR) : à refaire avec `-fy` |
| 7/12 | DMR/NXDN/C4FM | `fsk4_check.py` (histogramme des symboles) sur les 3 dumps | Captures de 0,9-1,3 s seulement (au lieu de ~10,4 s), saturation 0 dBFS (0,06-0,3 %), aucun des 3 ne montre les 4 niveaux 4FSK ; pic à 0 exact en C4FM = paquets UART perdus remplis de zéros ? À vérifier (sortie bbdump, comptage des zéros, CSV) avant de juger le démodulateur |

**7/12 soir, suite de l'analyse des dumps :** très peu de zéros (DMR 0,
NXDN 720, C4FM 2880 échantillons) : pas de perte de paquets notable.
`fsk4_check.py` avec recherche du débit (±3 %) : débits trouvés incohérents
(-2,55 %, +0,10 %, +1,15 %) et toujours aucun des 4 niveaux. L'écart
d'horloge n'est pas la cause. Tous les modes numériques passent par le même
chemin RX plat que le M17 (`flatMode()` dans `radio_C62.cpp`). Prochain
test : capture témoin en M17 d'un signal M17 connu, pour valider la méthode,
puis préciser mode de capture, émetteur (distance, puissance) et sortie de
`c62_bbdump.py` (captures de ~1 s au lieu de ~10,4 s).

**7/12 soir, nouvelles captures (RSSI -5 à -7 dBm, émetteur collé) :**
- DMR et C4FM : signal 4FSK propre, 4 niveaux nets (±0,8 / ±0,27),
  débit exact (+0,00 %), -9 dBFS sans saturation. La chaîne RX plate de la
  C62 convient au DMR : DMR RX faisable sans toucher à la partie radio.
- Les captures précédentes (saturées, sans 4 niveaux) étaient mauvaises.
- Captures courtes = Ctrl-C trop tôt (l'audio arrive ~9x moins vite que le
  temps réel à 115200 bauds), pas un bug.
- `dsd-fme -fs` sur DMR : 0 sync malgré le signal propre, polarité
  inversée probable : à refaire avec `-xr` / `-fa`. C4FM à refaire avec
  `-fy`. NXDN : `burst000` = bruit avant émission, analyser `burst001`
  (-38 dBm, 13 échantillons saturés).

**7/12 soir, dsd-fme avec les bonnes options :**
- NXDN (`nxdn_burst001.wav`, -38 dBm) : `dsd-fme -fi` décode (sync
  NXDN48, RAN 01, VCALL groupe Src=12152 TG=10, 12 erreurs audio). La
  partie radio de la C62 est bonne en NXDN RX : le problème RX est dans
  le firmware (nxdn_modem.c / fsk4.c / dv_link.c / mbe_codec.c). Ce WAV
  sert de référence pour tester le démodulateur NXDN sur PC.
- DMR et C4FM : signaux 4FSK 4800 bauds propres et continus, mais rien
  décodé (`-fs`, `-fs -xr`, `-fy`, `-fa`). Les deux captures sont presque
  identiques et continues (un portatif DMR simplex émet 1 créneau sur 2) :
  l'émetteur n'envoyait sans doute pas du DMR/C4FM standard. À préciser :
  quel poste, quel mode ; essayer `-fz` (M17) et `-f1` (P25). Si c'était
  une radio OpenRTX en YSF, son TX C4FM est faux.
- `dsd-fme -fz` sur `dmr_burst000.wav` : syncs M17 STR. Les captures
  « DMR » et « C4FM » étaient du M17 (l'émetteur était en M17 ; le mode
  YSF d'OpenRTX passe par dv_io, pas par le modulateur M17). Bon test
  témoin (la capture marche), mais DMR et C4FM restent à capturer avec un
  vrai émetteur DMR / Yaesu C4FM.

**7/12 nuit, NXDN RX : banc de test sur PC et correctif.**
Banc hors radio (`nxdn_bench.c`, dans le scratchpad de la session) : il
lit `nxdn_burst001.wav` (48 kHz), décime 1 sur 6 comme `csk6_codec.c`, et
passe le vrai code `nxdn_modem.c` + `nxdn.c` du firmware, avec la même
logique que `pull_nxdn()` (sync exacte, onset_reacquire coupé à la 1re
trame).
- Le dump : 0-0,6 s bruit de squelch ouvert (RMS ~13700), puis NXDN de
  0,62 à 1,55 s (RMS ~1900), 4 niveaux très propres, débit exact.
- Firmware tel quel : 0-1 trame décodée sur ~11 (dsd-fme : 8). Le suivi
  d'offset part à ±12000 pour ±2000 de signal et le démodulateur se
  resynchronise sans cesse.
- Cause : l'inverse du passe-haut 40 Hz en RX (`nx_rxm.post`), qui
  amplifie jusqu'à 32x sous 40 Hz le bruit qui précède le signal.
- Sans lui : 3 à 7 trames selon le décalage de décimation. Une décimation
  filtrée n'apporte rien. Reste une faiblesse d'acquisition (un décalage
  donne 0 trame) : à améliorer plus tard.
- Correctif : `dv_link.c`, suppression de `nxdn_hpf_inverse_init(
  &nx_rxm.post, ...)` (le TX `nx_tx.pre` est inchangé). Compile.
- À tester sur la radio : NXDN RX depuis le poste de référence.
- Même schéma en C4FM (`ysf_hpf_inverse_init(&ysf_rxm.post, 40, ...)`) :
  suspect pour l'audio RX C4FM, à vérifier avec une vraie capture C4FM.

**7/12 nuit, NXDN RX, suite.** Test radio après le correctif HPF : RX
toujours instable, voix quasi inaudible. TX vers le poste de référence :
bon, avec une « vague rapide » dans la voix (à traiter ensuite).
Banc étendu au décodage voix (vocodeur compilé sur PC) :
- Table de désentrelacement AMBE+2 RX de `mbe_codec.c` identique à celle
  de la bibliothèque (`MBE_LAYOUT_DMR`) : pas en cause.
- Trames décodées : voix quasi parfaite (0-0,2 erreur corrigée par trame
  voix). La voix inaudible vient des trames perdues.
- Tolérance de 1-3 dibits sur la sync : n'aide pas.
- Cause : l'acquisition. Après chaque redémarrage, le test « les symboles
  tombent-ils sur leurs niveaux » arrive au bout de 32 symboles
  (`ONSET_GUARD`), avant que la boucle de timing soit calée : le
  démodulateur redémarre sans fin pendant l'appel.
- Balayage : délai 32/64/96/128 x seuil x7/x5/x4. Retenu : délai 96, seuil
  x7 inchangé (x4 se laisse tromper). Trames décodées sur les 6 phases de
  décimation : 3 7 0 5 7 5 -> 8 8 9 8 8 8 (dsd-fme : 8).
- Correctif : `nxdn_modem.c`, `ONSET_GUARD = 96`. Firmware compile.
- `ysf_modem.c` a le même test d'onset : même faiblesse probable en C4FM.
