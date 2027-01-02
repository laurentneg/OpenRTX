# Suivi des modifications C62 (OpenRTX)

Fichier de reprise : ce qui a été demandé, ce qui est fait, ce qui reste à
tester. Mettre à jour à chaque essai sur la radio.

- Machine : Linux, dépôt `~/OpenRTX`, branche `c62_full_modes` (réunit
  `ui-refonte-wip-laurent-20261213` et `c62_tetra_f4alt_spectrum_am`, 14/12).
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
| USB/LSB | **Validé par Laurent (8/12)**, essai 2 | Gelé : ne plus modifier sans demande expresse |
| NXDN 6,25 | **Validé par Laurent (8/12), RX et TX, gelé** (`8d0a484b`) | Ne plus modifier sans demande expresse |
| C4FM | Correctifs TX/RX du 8/12 (écrêtage, FICH, passe-haut RX, polarité) : à tester avec le FT5D | Essai TX et RX avec le FT5D, lignes `dv tx:` / `dv rx:` |
| D-STAR | Refait le 8/12 (RX démod + resynchro, TX voix réelle) : banc PC OK, à tester avec le hotspot | Essai TX et RX avec le hotspot D-Star |
| dPMR | Non testé | Premier test |
| NXDN 12,5 | **Validé par Laurent (8/12), RX et TX, gelé** (`2d6c1781`) | Ne plus modifier sans demande expresse |
| Auto | **Validé par Laurent (8/12), gelé** (`2d6c1781`) | Ne plus modifier sans demande expresse ; ajout du NXDN 12,5 à décider |
| Tonalité 1750 Hz | Présente, réglage OK (8/12) | Essai d'ouverture d'un vrai relais (9/12) |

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

### Voix forte ou poste AM proche : l'audio coupe (demandé le 14/12/2026)

Cause : l'AGC de la puce suit l'enveloppe AM. Sur une voix forte ou une
porteuse puissante elle baisse le gain de plusieurs dizaines de dB ; le
RSSI est lu après ce gain, il chute aussi, passe sous le squelch, et
l'audio se coupe.

Correctif (AM seulement, USB/LSB inchangés) :
- `BK4819.c/.h` : AGC logicielle `bk4819_am_fix_*()`, reprise de
  l'« AM fix » du firmware UV-K5/K1 custom. AGC de la puce bloquée sur
  REG_13 ; table de 29 pas de 3-4 dB, de -93 dB au gain d'origine
  0x03BE (-7 dB, inchangé pour les signaux faibles). Cible RSSI -89 dBm :
  baisse immédiate au-dessus (saut direct si +10 dB), remontée d'un pas
  par tick seulement 7 dB sous la cible et 300 ms après la dernière baisse.
- `radio_C62.cpp` : `radio_amAgcTick()` (toutes les 30 ms en réception AM)
  et RSSI AM corrigé du gain retiré : squelch, S-mètre et scan voient le
  niveau antenne. Le log `-DC62_AM_DIAG=ON` affiche aussi `cut` (dB retirés).

Tests à faire : station AM forte (voix forte) et porteuse proche, plus de
coupure ni de saturation ; signal faible inchangé ; S-mètre cohérent ;
AM -> FM -> USB -> AM. Réglages : si ça sature encore, baisser la cible
(`BK4819_AM_FIX_TARGET`, par ex. -95 dBm) ; si le son pompe, allonger
`BK4819_AM_FIX_HOLD_MS`.

## USB/LSB

### Demandé

LSB et USB ne décodent rien (8/12/2026).

### Cause trouvée

En USB/LSB, le BK4819 tenait un gain fixe, index 6 de l'échelle manuelle
(0x013B sur REG_13..REG_10, AGC bloquée). Décodé comme le firmware
UV-K1/K5 (LNA court -24, LNA -19, mixeur 0, PGA -15), cela fait -58 dB :
le plus faible pas de la table d'origine. Seul un émetteur tout proche en
sortait, et comme le RSSI baisse avec le gain, il restait sous le squelch,
donc l'audio ne s'ouvrait pas. Le firmware UV-K1/K5 de référence laisse
tourner l'AGC normale (table FM) en USB.

Le chemin audio (BASEBAND2, IF à 0, décalage LO de -3 kHz et mélange à
3 kHz pour la LSB, AFC coupée) est inchangé et conforme à cette référence.

### Correctif (8/12/2026, non commité)

- `platform/drivers/baseband/BK4819.c/.h` : nouvelle fonction
  `bk4819_set_ssb_agc()` : AGC de la puce active (index 3), table et seuils
  FM (ceux que `bk4819_set_am()` a sauvés : REG_13..REG_10, REG_14,
  REG_49). Elle efface aussi la table AM (REG_14 = 0, REG_49 50/32) quand
  on passe d'AM à USB.
- `platform/drivers/baseband/radio_C62.cpp` : USB/LSB appellent
  `bk4819_set_ssb_agc()` au lieu du gain manuel fixe.
- **AM non modifiée** : `bk4819_set_am()`, `bk4819_set_am_agc()`, le filtre
  AM du codec et la branche AM de `radio_enableRx()` sont identiques.

Compilé le 8/12 (`-DC62_MBE=ON -DC62_BASEBAND_DUMP=OFF`).

### Tests à faire

1. Squelch à 0 ou bas (la BLU n'a pas de porteuse, le RSSI ne monte que
   sur la voix). USB sur une station BLU connue (144,300 MHz ou balise),
   faible puis forte : la voix doit être compréhensible.
2. LSB sur un signal LSB (ou générateur) : voix compréhensible, pas
   inversée.
3. Signal fort : pas d'écrêtage ni de pompage gênant.
4. Passage FM -> AM -> USB -> LSB -> FM : chaque mode reçoit normalement,
   **l'AM reste comme validée**.

Si la BLU sature sur signal fort : baisser les seuils AGC REG_49 pour la
seule BLU, ou atténuer davantage dans `shape_voice()` (codec). Si le son
est étouffé ou coupé au-dessus de 1,5 kHz : élargir le filtre RF (REG_43)
pour la seule BLU, par exemple 0x3448 comme le firmware UV-K5 en 12,5 kHz.

### Essai 2 (8/12/2026)

Retour de l'essai 1 : tout est saturé au maximum, inintelligible. Avec les
seuils AGC FM (84/56), la puce garde un niveau FI élevé : c'est fait pour
le limiteur FM, pas pour un détecteur linéaire. Le firmware UV-K5 sort le
son directement de la puce ; sur le C62 il passe par l'ADC du codec, qui
écrête.

- `bk4819_set_ssb_agc()` applique maintenant la table et les seuils AGC
  de l'AM (50/32, FI environ 34 dB plus basse), en appelant
  `bk4819_set_am_agc()` sans la modifier. Ce réglage est validé en AM, sur
  les mêmes gains AF.
- `radio_C62.cpp` : en USB/LSB seulement, REG_48 gain AF RX-1 à -6 dB
  (le détecteur produit est plus chaud que l'AM). La valeur d'avant est
  sauvée en entrant en USB/LSB et remise en sortant, donc l'AM et les
  autres modes gardent leurs gains AF.
- Code AM toujours inchangé.

Si c'est encore saturé : passer `C62_SSB_REG48_GAIN1` à 0x0800 (-12 dB)
ou 0x0C00 (-18 dB). Si c'est trop faible : 0x0000 (0 dB). Si le niveau
est bon mais la voix reste inintelligible : capture du signal BLU avec
`c62_bbdump.py` pour voir la bande passante et la fréquence.

### Résultats

| Date | Test | Résultat |
|------|------|----------|
| 8/12/2026 | Essai 1, AGC table FM | Tout saturé au maximum, inintelligible |
| 8/12/2026 | Essai 2, AGC table AM, AF -6 dB | OK, LSB et USB validés par Laurent. Code BLU gelé |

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

**8/12, NXDN RX : plus rien après le premier appel.** Comparaison avec
`f068c474` (dernier état d'avant les travaux, chemin `fsk4` à 48 kHz,
métadonnées seulement) : tout le RX NXDN actuel (`nxdn_modem.c` à 8 kHz,
voix) vient du commit Windows `68273360`. Fichiers manquants : tous
présents depuis `b2224dc2`, rien à pousser depuis Windows.
- Cause : `pull_nxdn()` coupe le test d'onset du démodulateur
  (`nx_rxm.onset_reacquire = false`) au premier bon trame, et plus rien
  ne le remet (seul `dv_link_reset()`, donc un changement de mode ou une
  émission, le remettait). Après le premier appel, le suivi de niveau se
  cale sur le bruit de squelch ouvert (~7x le signal), toutes les
  trames suivantes sont lues en niveaux intérieurs : plus de sync.
- Banc PC (`nxdn_seq.c`, scratchpad) : `nxdn_burst001.wav` joué trois
  fois avec 3 s de bruit entre les appels. Avant : 8 0 0 trames
  décodées (pour les 6 phases de décimation). Après : 8-9 / 9 / 8-9.
- Correctif `dv_link.c` : compteur de symboles depuis la dernière bonne
  trame ; au-delà de 300 ms (720 symboles NXDN, 1440 C4FM) le test
  d'onset est réactivé. Même chose en C4FM (`ysf_rxm`, même schéma).
- Non modifiés : AM, USB/LSB, M17, TETRA, TX NXDN.
- Firmware compilé (`-DC62_MBE=ON -DC62_BASEBAND_DUMP=OFF`, FLASH 59 %,
  RAM 74 %).
- À tester : 3 appels ou plus de suite depuis le relais de référence,
  sans toucher à la radio entre eux. Relever sur la console les lignes
  `dv rx: superframes …, decode max … ms`.
- Restent suspects, non prouvés : AFC (REG_73 bit 4) remise en marche
  par le mode FM et héritée par les modes numériques depuis
  `68273360` ; passe-haut inverse RX en C4FM (`ysf_rxm.post`) ; le
  `ysf_burst000.wav` disponible ne contient pas de C4FM (0 sync).

**8/12 midi, test NXDN de Laurent après `73f5aecd`.** Émission C62 vers
AnyTone 890 : bonne dans l'ensemble, quelques mini-coupures ; réception
C62 un peu meilleure. Informations affichées correctes. Le son coupe dès
que Laurent parle fort, pas en chuchotant.
- Banc PC (`enc_b.c`, vrai encodeur `mbe_codec.c` + mbevocoder) : voix
  de 0,05x à 16x la pleine échelle (écrêtée puis /4 comme
  `voice_bits()`), 0 échec d'encodage, décodage normal. Le vocodeur
  n'explique pas les coupures.
- Pistes : retard de l'encodeur sur la C62 (trames de silence), ou
  mélange micro / bande de base dans le CSK6 ou son DSP.
- Demandé à Laurent : lignes console `dv tx:` fort / chuchoté, et essai
  M17 en parlant fort.

**8/12 après-midi, coupures en émission NXDN : l'encodeur est trop lent.**
Logs de Laurent (émission NXDN) : `superframes 12-13, silence 4` par
seconde, encodeur jusqu'à 34-40 ms par trame de 20 ms. Un tiers des
supertrames émises sont du silence, faute de voix encodée à temps : les
mini-coupures. M17 en écho : pas de coupure (micro saturé, à traiter à
part).
- Profil sur PC (gprof, mêmes options que le firmware) : 73 % du temps
  dans `imbe_vocoder::autocorr()` (estimation du pitch : 341 décalages
  x ~300 produits par trame, chacun 3 appels non inlinés `L_mult`,
  `L_shr`, `L_add`), ~250 000 appels d'opérateurs ETSI par trame.
- Correctif `platform/targets/c62/CMakeLists.txt` (patch du vocodeur
  téléchargé, comme les patchs déjà présents) :
  1. `autocorr()` : chemin rapide en 64 bits, retour à la boucle
     d'origine si un terme ou une somme partielle saturerait (résultat
     identique). Marqueur pour ne pas patcher deux fois.
  2. `src/analysis/imbe_vocoder/*.cc` compilés en une seule unité
     (`build_c62/mbe/imbe_unity.cc`) pour que les opérateurs soient
     inlinés.
- Vérifié sur PC : trames AMBE identiques au bit près (voix normale et
  voix x20 écrêtée), 0,58 -> 0,21 ms/trame (x2,8). Sur la C62 le gain
  devrait être plus grand (appels plus coûteux). Objet ARM : plus aucun
  appel dans `autocorr`. Firmware compilé (FLASH 59,8 %).
- À tester : émission NXDN, voix forte et chuchotée ; lignes `dv tx:`
  attendues avec `silence 0` et `thread` bien sous 20 ms.

**8/12, test de Laurent après `d4dc9676`.** Émission NXDN depuis la C62 :
**parfaite**. Réception : OK quand l'autre poste chuchote, coupe en voix
normale.

**Réception NXDN qui coupe en voix normale : le décodeur est trop lent.**
Log RX précédent : `decode max 27-30 ms` et 11-19 `speaker gaps` par
seconde (il faut 1 trame de 20 ms toutes les 20 ms).
- Cause : `mbe_render_voiced_interpolated()` (mbelib.c du vocodeur)
  calcule la synthèse des harmoniques voisées par une récurrence en
  `double`, échantillon par échantillon, pour toutes les harmoniques
  (jusqu'à 56, `MBEVOCODER_CHIP_MEASURED`). Le Cortex-M33 n'a pas de FPU
  double : tout passe par l'émulation logicielle. La voix normale est
  voisée (lente), le chuchotement est non voisé (pas concerné) :
  exactement le symptôme.
- Correctif `platform/targets/c62/CMakeLists.txt` : la même récurrence
  en `float`. Sur PC, 81 dB de SNR contre la version double, 3 LSB
  d'écart au plus : inaudible. Objet ARM : plus d'appel `__aeabi_d*` ni
  `cos`/`sin`/`pow` double dans `mbe_synthesizeSpeechCore`. Firmware
  compilé (FLASH 59,4 %).
- À tester : réception NXDN en voix normale et forte ; lignes `dv rx:`
  attendues avec `decode max` bien sous 20 ms et `speaker gaps` ~0
  pendant l'appel.

**8/12, réception NXDN validée par Laurent** après `24cda3fc` (« ça
fonctionne »). **Réception C62 gelée** (démodulateur `nxdn_modem.c`,
`pull_nxdn()`, décodeur AMBE et sortie audio) : aucune modification sans
demande expresse de Laurent.

**8/12, émission NXDN : voix trop faible.** Sur l'AnyTone 890, volume au
maximum pour une écoute normale (le même signal reçu sur la C62 : mi-course).
- Cause : `voice_bits()` (et le chemin C4FM V/D-2) divisait le micro par 4
  avant l'encodeur (-12 dB), contre des trames « rejetées » qui venaient
  en fait de l'encodeur en retard (corrigé par `d4dc9676`).
- Correctif `dv_link.c` : `DV_MIC_DIV` = 1 (plus de division), +12 dB.
  L'encodeur accepte la pleine échelle et l'écrêtage sans erreur (banc
  PC). Réception, AM, BLU non touchés.
- À tester : émission NXDN vers l'AnyTone, volume à mi-course ; voix
  forte et normale. Si la voix sonne dure ou saturée : `DV_MIC_DIV` 2
  (+6 dB seulement).

**8/12, NXDN 6,25 kHz validé et clôturé par Laurent** (émission à +12 dB
« parfait »). Gelé : aucune modification du NXDN 6,25 (RX et TX) sans
demande expresse. Suite demandée : NXDN 12,5 kHz, avis sur un mode
« inverted », correction de YSF et D-STAR.

**8/12, réponses de Laurent.** AnyTone en NXDN 9600 : dsd-fme décode
« Group Call 9600bps/EHR (02) », RAN 01, polarité normale : même vocodeur
EHR (AMBE+2 3600) que le 6,25, NXDN 12,5 faisable. Mode « inverted » jugé
inutile (RX NXDN détecte déjà la polarité ; ajoutée en C4FM). Radios de
test : Yaesu FT5D (C4FM), hotspot D-Star. Log TX C4FM : « superframes 0,
silence 0 » parce que ces compteurs ne comptaient que le NXDN ;
l'encodeur tournait (thread 23-25 ms, late 0-1/50).

**8/12, C4FM : correctifs (à tester avec le FT5D).**
- TX, écrêtage : à +-2700 Hz (gain 23000 = 2400 Hz), 8 % des
  échantillons dépassaient la pleine échelle (dépassement de l'impulsion
  RRC + pré-compensation du passe-haut, banc PC). Et -32768, inversé par
  le chemin TX de la C62, repassait à -32768 : pic pleine échelle de
  mauvais signe. Correctif : échantillons x2/3 (`YSF_TX_GAIN`), mot de
  déviation BK4819 x3/2 en C4FM seulement (`0x1843` au lieu de `0x1582`,
  `radio_C62.cpp`), limite symétrique +-32767 (`ysf_modem.c`) : même
  +-2700 Hz, ~0,1 % d'échantillons écrêtés. Hypothèse : REG_40 linéaire.
  Si le FT5D décode mal, essayer 0x1582 et gain x1 pour comparer.
- TX, FICH : comme DMR2YSF (MMDVM_CM) vers les Yaesu : CS = 2, FT = 6,
  FN 0..6 (avant : FT 0 et FN 0..7, numéros hors plage). V/D-1 : Dest +
  Src seulement à FN 0. Couche trame vérifiée contre MMDVMHost : tables
  d'entrelacement FICH/DCH/VD2 et blanchiment identiques.
- RX : plus de passe-haut inverse 40 Hz (même cause que NXDN
  `98d0b2a3`) ; polarité inversée détectée (sync inversée + CRC FICH) ;
  une trame dont seule la DCH est en erreur garde sa voix.
- Console : `dv tx:` / `dv rx:` comptent maintenant les trames C4FM
  (1 trame = 1 « superframe », silence = trame sans voix prête).
- NXDN, AM, BLU, M17, TETRA non touchés.

**8/12, D-STAR : reprise RX et TX (banc PC en boucle, à tester avec le
hotspot).**
- Banc PC : `dv_link.c` compilé sur PC, émission 48 kHz (`dv_link_tx`),
  décimation 1/6 comme le codec de la C62, réception 8 kHz
  (`dv_link_rx`), vocodeur remplacé par des trames repères.
- RX, causes trouvées :
  - démodulateur : somme de 3 échantillons (1,8 bit à 1,67 éch./bit) et
    horloge entière : **7 % d'erreurs de bit sur signal propre**, l'en-tête
    passait rarement. Refait : interpolation au centre du bit, passages
    par zéro interpolés, suivi d'offset lent. Banc : 0 erreur, aussi
    inversé, +-200 ppm et avec bruit ;
  - la voix s'arrêtait 300 ms après l'en-tête (écran rafraîchi seulement
    par une sync lue dans le mauvais ordre de bits) ;
  - aucune resynchro : maintenant recalage +-2 bits sur la sync de données
    (toutes les 21 trames), fin d'appel après 2 syncs manquées ;
  - entrée tardive (sans en-tête) sur la sync de données exacte, deux
    polarités ;
  - slow data : octets LSB en premier, désembrouillés (70 4f 93), message
    texte 4 blocs de 6 octets (0x40..0x43), affiché sans en-tête.
- TX :
  - voix réelle : le thread encodeur (comme NXDN/C4FM) encode en AMBE
    3600x2400 ; l'encodeur D-STAR est créé à l'entrée dans le mode (en
    réception), jamais pendant l'émission (cause du blocage d'origine),
    jamais recréé après un échec (silence codé alors) ;
  - silence AMBE D-STAR standard (9e 8d 32 ...) si la voix est en retard ;
  - sync de données et remplissage dans le bon ordre de bits, message
    texte `dstar_msg` dans la slow data ;
  - fin de transmission (1010 x 32 + motif de fin) avant de couper la
    porteuse.
- Banc : 190 trames sur 190, en-tête et message décodés, 0 erreur.
- Risque non vérifiable au banc : la polarité TX vue par le hotspot (MMDVM
  ne la détecte pas toute seule). Si le hotspot ne voit rien, c'est le
  premier suspect.

**8/12, essais de Laurent (FT5D, hotspot) et correctifs.**
- C4FM, émission C62 : narrow OK en DN et V/D-1 ; wide KO partout ; VW
  (« VM ») : bruit, normal, l'émission VW (IMBE) n'existe pas encore ;
  Data FR ne porte pas de voix.
- C4FM, réception C62 : DN, V/D-1 OK ; VW : appel affiché, aucun audio
  (non décodé). Parfois la C62 restait en réception après la fin.
- D-STAR : la C62 reçoit le hotspot mais coupe toutes les ~0,5 s ; le
  hotspot et dsd-fme ne reçoivent rien de la C62.
- Correctifs :
  - C4FM VW en réception : IMBE 7200x4400 (`mbe_decode_imbe_vw`,
    entrelacement YSF VW de mbevocoder, vérifié contre MMDVMHost) ;
    première trame (FN 0, FT 1) : DCH + 2 blocs, sinon 5 blocs.
  - C4FM wide : mot de déviation 0x843 (au-dessus de 0x800, débordement
    soupçonné) remplacé par 0x7c0, échantillons x1410/1984 (0,2 %
    écrêtés au banc). Hypothèse à confirmer à l'essai.
  - Blocage en réception : le verrou (`locked`) expire seul 300 ms après
    la dernière trame, même sans texte (trame d'un autre DG-ID).
  - D-STAR émission : les demi-tampons de 10 ms (48 kHz) attendaient
    chacun la trame micro suivante de 20 ms (`inputStream_getData`
    bloque) : une moitié sur deux en retard, le codec rejouait l'ancienne,
    flux GMSK faux dès l'en-tête. Demi-tampons de 20 ms (960 éch.).
  - D-STAR réception : décodage AMBE à la file (comme NXDN), une trame
    par passage ; avant, plusieurs décodages d'affilée faisaient prendre
    du retard aux bits jusqu'à en jeter 256 : la coupure régulière.
  - Console : `dv rx: D-STAR header, polarity normal|inverted` pour voir
    dans quel sens arrive le GMSK du hotspot.
- Banc D-STAR repassé : 190/190 trames, 0 erreur.
- Reste : émission C4FM VW (encodeur IMBE), NXDN 12,5.

**8/12 (2), deuxième série d'essais de Laurent et correctifs.**
- Relevés : C4FM V/D1 émis vers FT5D OK (thread 27-32 ms, retards
  seulement à la 1re seconde) ; FT5D en VW reçu en DN : 1 supertrame
  puis rien, audio ~250 ms. D-STAR réception : coupure toutes les
  ~1,2 s (piste audio arrêtée/relancée). D-STAR émission : thread
  31-42 ms, 11-12 trames de silence/s, hotspot et dsd-fme muets.
- D-STAR, encodeur trop lent (silences) : quantificateur pondéré de
  mbevocoder désactivé (`MBEVOCODER_DSTAR_WEIGHTED_QUANTIZER=0`,
  ~30 % du temps d'encodage au profilage hôte) ; `gmsk_tx` sur une
  table d'impulsions précalculée en entiers (sortie identique à ±1).
- D-STAR réception : seuil de synchro data relevé à 4 erreurs, fin
  d'appel seulement après 3 synchros manquées. Console :
  `D-STAR sync missed (frame, erreurs, décalage)`, `D-STAR call ended
  after N frames`, polarité à l'entrée tardive.
- C4FM : bilan par appel en console, `dv rx: C4FM call end: ...`
  (trames OK, FICH, rejet DG-ID, voix, dernier DT/FN/FT) pour comprendre
  l'arrêt du VW.
- Quick menu en C4FM : touche 1 = type (V/D1, Data, DN, VW), touches
  2 / 3 = DG-ID -/+ (réception et émission ensemble). Ligne 1 du menu
  dessinée pour le C4FM.
- Banc D-STAR repassé (normal, inversé +100 ppm bruit 0,3, -150 ppm
  bruit 0,5) : 0 erreur. Build C62 OK (flash 64 %, RAM 75 %).
- À retester : D-STAR (logs sync missed / call ended / polarity),
  C4FM VW (log call end), C4FM wide émission (0x7c0).

**8/12 (3), troisième série d'essais de Laurent et correctifs.**
- D-STAR réception : `sync missed` aux trames 21, 42, 63 à chaque fois
  (9-10 erreurs, donc pas de synchro dans la fenêtre), fin d'appel à 63,
  puis entrée tardive sur la synchro exacte suivante : c'est la coupure
  de ~1,2 s. La voix reste alignée entre deux : il manque des trames
  entières, pas des bits. Une demi-période d'entrée perdue (160 éch. à
  8 kHz = 20 ms) fait exactement une trame de 96 bits.
  - Correctif : une synchro exacte (≤ 1 erreur) vue sur une trame non
    attendue recale le compteur de supertrame (`D-STAR sync at frame N,
    expected at 21`). Au banc, avec une trame sur 7 ou 13 supprimée,
    l'appel ne coupe plus (avant : fin d'appel).
  - Diagnostic : `input late N` dans la ligne `dv rx:` par seconde
    (attente d'entrée > 30 ms = demi-tampon sauté).
- D-STAR émission vers le hotspot : l'en-tête partait avec flag1 = 0.
  MMDVMHost rejette un en-tête sans le bit répéteur 0x40 (« non repeater
  RF header received »). Flag 0x40 posé quand RPT1 n'est ni vide ni
  DIRECT. Rappel : RPT1 = indicatif du hotspot + module (ex. `F4XXX  B`),
  RPT2 = `F4XXX  G`, sinon MMDVMHost rejette aussi (« wrong repeater »).
- C4FM réception FT5D VW narrow : 16 trames (15 voix), 3 FICH ratés ;
  wide : rien. Le réglage narrow/wide de la C62 ne touche que
  l'émission. Ajout console : `C4FM FICH failed after N frames (sync
  errors E)` (5 premiers par appel).
- C4FM émission wide (C62 → FT5D) : déclenche mais son aléatoire avec
  échantillons doublés. Maintenant échantillons identiques au narrow
  (qui marche) et mot de déviation doublé : 0x7c0 → 0xf80 en wide.
- Noté : mbevocoder a un encodeur IMBE 7200x4400 avec la mise en trame
  YSF VW (`mbe_encoderCreate(MBE_RATE_IMBE7200x4400)`) : l'émission VW
  est faisable.

**8/12 (4), quatrième série d'essais et correctifs.**
- dsd-fme sur l'émission D-STAR de la C62 : en-tête décodé (RPT1/RPT2
  F4ALT B/G, flag REPEATER), synchros voix régulières, mais en
  `-DSTAR` = polarité inversée (le même dsd-fme montre le NXDN de
  l'AnyTone en normal). Hotspot muet : l'ADF7021 ne décode pas un GMSK
  inversé. Correctif : signe de la sortie GMSK D-STAR inversé
  (`ds_gmsk_tx`). La réception détecte la polarité seule.
- C4FM émission C62 → FT5D :
  - Wide avec mot 0xf80 : presque tout KO (pire que 0x7c0). Narrow :
    V/D1 OK, DN perturbé/coupé ou bruit de fond, VW et Data sans son
    (normal : pas d'encodeur VW, pas de voix en Data).
  - Mots essayés en C4FM : 0x843 KO, 0x7c0 son aléatoire, 0xf80 KO.
    Les mots hauts semblent non linéaires. Retour au plus près du M17
    validé : mot 0x633 (0x582 x 2700/2400), échantillons au pic M17
    (23000 = 2700 Hz) en wide, moitié en narrow. ~3,7 % d'échantillons
    écrêtés en wide (crêtes entre symboles).
- C4FM réception FT5D → C62 : narrow OK pour tous les types (VW
  compris) ; wide : DN OK, VW KO.
- Bruit de fond micro en V/D1 et DN : même chaîne micro que NXDN,
  pas de gain propre au C4FM. À comparer avec le NXDN.

**8/12 (5), cinquième série d'essais et correctifs.**
- D-STAR : dsd-fme lit la C62 inversée en `+DSTAR` (son parfait) mais
  le hotspot lui-même en `-DSTAR` : la C62 d'origine était dans le même
  sens que le hotspot, l'inversion est retirée. Vraie cause trouvée :
  RPT1/RPT2 de la C62 en `F4ALT B ` (module en 7e position), le hotspot
  attend `F4ALT  B` (module en 8e). MMDVMHost rejette (« wrong
  repeater »). Le module est maintenant replacé en 8e position à
  l'émission (`dstar_fix_module`).
- D-STAR réception : la réception du hotspot marche. Sons bizarres à
  chaque fin : le motif de fin (55 55 55 55 c8 7a) n'était pas reconnu,
  les trames suivantes puis le bruit étaient joués jusqu'à 3 synchros
  ratées. Fin d'appel détectée (≤ 4 erreurs sur 48 bits), console
  `D-STAR end of call after N frames`. Banc OK.
- C4FM émission (0x633) : wide marche maintenant en V/D1 ; DN coupé /
  perturbé en wide et narrow. Cause : `mbe_encode_ambe49` faisait un
  décodage complet (synthèse vocale) pour extraire les 49 bits, coût
  doublé, l'encodeur prenait du retard. Remplacé par FEC + désembrouillage
  seuls (mbe_eccAmbe3600x2450C0 / demodulate / eccData).
- Data FR : ne porte pas de voix (photos, GPS, texte) : déclenche sans
  son, normal.
- Reste : FT5D VW wide → C62 KO (logs FICH demandés), bruit de fond
  micro (comparaison NXDN demandée), émission VW (encodeur IMBE).

**8/12 (6), édition des champs DV (demande de Laurent).**
- En modifiant un indicatif existant (réglages DV), « supprimer »
  vidait tout le champ et l'ancien texte revenait à la frappe suivante :
  le curseur restait en position 0. Maintenant le curseur se place sur
  le dernier caractère (espaces de fin retirés) : supprimer efface un
  caractère à la fois, une touche ajoute à la fin. Même chose dans
  l'éditeur de canal. Corrige aussi Entrée sans modification, qui ne
  gardait que le premier caractère dans les réglages DV.
- Retour Laurent : RPT1 « F4ALT  B » : le B n'apparaissait pas dans la
  liste et revenait en « BF ». Deux bugs : l'enregistrement copiait 8
  octets bruts (le zéro de fin et des restes du tampon entraient dans
  le champ, la liste s'arrête au zéro) ; le rechargement lisait 10
  caractères d'un champ de 8 (débordait sur RPT2 : « BF4 »). Copie du
  texte seul complété d'espaces, rechargement sur 8 (zéro lu comme
  espace). RPT2 était épargné car suivi d'octets nuls.

**8/12 (7), D-STAR validé par Laurent (émission + réception hotspot).**
- Reste signalé : quelques ms d'artefacts en fin de transmission. Le
  motif de fin est maintenant cherché aussi à l'intérieur de la trame
  (≤ 2 erreurs hors début de trame) : une fin hors grille faisait jouer
  une trame à moitié motif. Banc : pas de fausse fin.
- Dual watch : le balayage ne s'arrêtait pas sur un VFO en réception
  numérique (seuls FM/AM/BLU, M17 et TETRA étaient pris en compte).
  D-STAR, NXDN, dPMR et C4FM tiennent maintenant le côté tant que des
  trames sont décodées (`dv_io_synced`).

**8/12 (8), tone burst FM (demande de Laurent).**
- PTT + MONI (la touche du quick menu) en FM : envoie la tonalité
  d'ouverture de relais tant que MONI est tenue. Générateur de tonalité
  1 du BK4819 (REG_70 gain 66, REG_71 = f x 10.32444), micro coupé
  pendant la tonalité, porteuse gardée (REG_30 modifié sans reset).
- Le BK4819 génère n'importe quelle fréquence : réglage Radio > Tone
  Burst : 1750 (défaut), 2100, 1000, 1450 Hz. Stocké dans les 4 bits
  libres de l'octet `kbd_timer` des réglages : taille et disposition de
  la sauvegarde inchangées (valeur 0 = 1750 Hz pour les sauvegardes
  existantes).
- À vérifier à l'essai : ouverture du relais, fréquence exacte (facteur
  10.32444 repris du firmware Quansheng) et niveau de déviation.

**8/12 (9), DMR (reprise, demande de Laurent).**
- Nouveau mode DMR (Tier I/II direct, vers un hotspot MMDVM ou une autre
  radio en direct). Option de compilation `C62_DMR`, activée avec
  `-DC62_MBE=ON` comme les autres modes numériques. Cycle des modes :
  … C4FM → DMR → M17.
- Couche 2 (`protocols/DMR/dmr.c`) : mots de sync (BS, MS, direct TS1/TS2),
  slot type Golay(20,8), EMB QR(16,7), BPTC(196,96), LC complet RS(12,9)
  (masques en-tête / fin), LC embarqué (4 fragments, Hamming(16,11) +
  somme de contrôle 5 bits), 3 trames AMBE+2 par burst. Testé avec des
  erreurs injectées (jusqu'à 3 bits par champ).
- Modem : celui du C4FM (même filtre RRC 0.2, même 4800 symboles/s, même
  correspondance des dibits), gain d'émission ramené à 1944 Hz pour le
  symbole extérieur, même mot de déviation 0x1633. Décodage voix par le
  vocodeur AMBE+2 déjà validé en NXDN / C4FM V/D1.
- Réception : un slot est suivi (burst toutes les 288 symboles). Le
  démodulateur C4FM a une fenêtre optionnelle (désactivée en C4FM, rien
  ne change pour lui) : la grille de symboles n'est plus redémarrée par
  la détection d'attaque, une intégrale tient la dérive d'horloge
  (±200 ppm au banc) et, si l'autre slot est du bruit (radio qui
  n'émet que 30 ms sur 60), les niveaux ne bougent que sur le slot suivi.
  La polarité est trouvée sur un en-tête ou une fin dont le LC passe sa
  parité (sync voix et data sont l'inverse l'une de l'autre) et gardée.
  Affichage « ID > TG208 » (ou « ID > ID » en privé) depuis l'en-tête ou
  le LC embarqué (entrée en cours d'appel), fin d'appel sur le
  terminateur. Le dual watch tient le côté pendant un appel DMR.
- Émission : comme MMDVM_HS en simplex : porteuse continue, notre burst
  dans un slot et le remplissage PR_FILL de MMDVM dans l'autre ; syncs
  « mobile » (MS) que le hotspot attend ; 3 en-têtes LC, supertrames
  voix (sync en A, EMB + LC embarqué en B..E, nul en F), 2 terminateurs.
- Banc PC (appel émis puis reçu, 144 trames) : porteuse continue et
  salves 30 ms, bruit, ±80 ppm, polarité inversée, passe-haut 10 à 40 Hz,
  entrée en cours d'appel : identifiants et voix décodés ; aucun
  verrouillage sur 60 s de bruit.
- Réglages par canal (Éditer le canal, mode DMR) : My ID, TG/ID, CC
  (code couleur, 1 par défaut comme MMDVM), Call (Group / Private).
  Stockés dans des champs existants (IDs dPMR, octet NXDN libre) : pas
  de changement de la sauvegarde. Quick menu : 1 groupe/privé, 2/3 CC.
- À tester : réception du hotspot (CC du hotspot = CC du canal),
  émission vers le hotspot avec son vrai ID DMR, réception d'une radio
  DMR en direct.

**8/12 (10), DMR : time slot (demande de Laurent).**
- Nouveau réglage TS (1 ou 2, 2 par défaut comme un hotspot MMDVM
  simplex) dans Éditer le canal (mode DMR) et touche 4 du quick menu.
  Bit 5 de l'octet de drapeaux DMR, sauvegardé avec le reste.
- Réception : une salve de relais (sync BS) n'est suivie que si le TC
  du CACH qui la précède désigne le slot choisi ; une sync directe
  TS1/TS2 doit correspondre au slot choisi ; les syncs MS (hotspot,
  radio simplex) n'ont pas de slot et restent acceptées.
- Émission : inchangée (syncs MS, sans slot, comme MMDVM_HS en DMO).
- Tous les réglages DMR (My ID, TG/ID, CC, TS, Call) sont déjà
  sauvegardés par canal et dans le contexte de chaque VFO (bloc DV
  complet des canaux et de VFO A/B).
- Banc : décodage complet inchangé, aucun verrouillage sur 60 s de bruit,
  décodage du CACH vérifié pour TS1/TS2. Build OK (FLASH 65 %, RAM 76 %).

**8/12 (11), mode Auto (demande de Laurent).**
- Nouveau mode « Auto », réception seulement (PTT refusé avec un bip),
  en fin du cycle des modes (après TETRA) et dans Éditer le canal.
  Option `CONFIG_DVAUTO`, activée quand D-STAR, NXDN, C4FM et DMR sont
  compilés (`-DC62_MBE=ON`).
- Chemin plat à 8 kHz ; les récepteurs D-STAR, NXDN 6.25, C4FM et DMR
  tournent tous sur les mêmes échantillons (code de réception inchangé,
  seulement appelé tour à tour). Le premier qui a un appel confirmé
  prend la main jusqu'à 300 ms après la fin de l'appel, puis tout est
  réinitialisé et l'écoute de tous reprend.
- Confirmation : NXDN et C4FM sur trame valide ; D-STAR sur en-tête, ou
  après une entrée tardive sur la sync suivante (l'entrée tardive seule
  verrouillait sur du bruit environ une fois en deux minutes) ; DMR sur
  un LC d'appel (en-tête ou LC embarqué), car une sync voix DMR seule
  (symboles extérieurs seulement) se retrouve dans le D-STAR ou la FM
  à peu près chaque seconde. La voix décodée avant confirmation n'est
  pas jouée.
- Moniteur : RAN, DG-ID et slot DMR ignorés.
- FM : porteuse au-dessus du squelch (RSSI, même hystérésis que le
  mode FM) sans appel numérique pendant 300 ms : l'audio plat part au
  haut-parleur après passe-haut 300 Hz (ordre 4, coupe le CTCSS),
  désaccentuation 750 µs et passe-bas 2,8 kHz. Gain `AUTO_FM_GAIN` 1,5
  à régler à l'oreille ; la console affiche « dv auto: FM peak in … out
  … » chaque seconde. Un appel numérique reconnu coupe la FM.
- Affichage : « Auto », puis « Auto DMR » / « Auto FM » … et
  l'indicatif. Console : « dv auto: locked on N » (0 D-STAR, 1 NXDN,
  3 C4FM, 4 DMR) et « dv auto: end of N ».
- Banc (scratchpad auto/ab.c) : appels complets D-STAR 141/141 trames,
  NXDN 144/144, DMR 144/144, C4FM identique au mode C4FM seul ; entrée
  tardive dans les quatre ; aucun verrouillage ni son sur 120 s de
  bruit ; FM 1 kHz + CTCSS 88,5 joué. Build OK (FLASH 65 %, RAM 76 %).
- Pas dans cette version : M17, dPMR (chaînes à 48 kHz), émission.
- À tester : charge CPU réelle (quatre démodulateurs), niveau FM.

**8/12 (12), NXDN 12,5 kHz (9600 bit/s, EHR) (rappel de Laurent).**
- Réglage par canal : Éditer le canal (mode NXDN) → BW 6.25 / 12.5, ou
  touche 4 du quick menu (elle ne faisait plus rien en NXDN). Bit 6 de
  l'octet NXDN du canal (`nxdn_96`, libre côté DMR), sauvegardé par
  canal et par VFO. Affichage « NXDN 12.5 R.. ».
- Même trame de 192 symboles que le 6,25, à 4800 symboles/s (40 ms) :
  modem C4FM (RRC 0,2, même codage des dibits), ±2400 Hz en symbole
  extérieur (mot de déviation 0x1633 comme C4FM/DMR, pas de mode étroit).
  Réception : `pull_nxdn` (gelé) appelé tel quel sur les dibits du
  modem 4800 ; file vocale, vocodeur EHR et audio partagés.
- Émission : préambule, 2 trames VCALL, puis en alternance une trame
  voix (4 trames AMBE+2 = 80 ms) et une trame VCALL (l'EHR ne remplit
  qu'une trame de 40 ms sur deux), puis TX_REL. L'alternance est une
  hypothèse (dsd-fme indique des trames voix et données mélangées en
  NXDN96) : à vérifier avec l'AnyTone et dsd-fme.
- NXDN 6,25 inchangé (banc identique : 144/144 trames).
- Banc boucle 12,5 : 148/148 trames sans bruit et jusqu'à σ 2000 ;
  entrée en cours d'appel OK. Build OK (FLASH 65 %, RAM 76 %).
- Pas encore dans le mode Auto.

**8/12 (13), validations de Laurent.** NXDN 12,5 kHz (RX et TX) et mode
Auto validés sur l'air : gelés, ne plus modifier sans demande expresse.
Tonalité 1750 Hz présente et réglage OK ; ouverture d'un vrai relais à
essayer le 9/12.

**8/12 (14), DMR : retours de Laurent (TS, TG, ID, contacts, Moni).**
- TS en émission : la C62 émettait avec les syncs « mobile » (MS), qui
  ne portent pas de créneau ; l'AnyTone affichait donc toujours TS2.
  Elle émet maintenant avec les syncs direct-mode TS1 ou TS2 du canal.
  Banc : 144/144 trames en DMR seul et en Auto.
- DMR ID global : Paramètres → Digital → DMR → DMR ID. C'est la source
  de tous les appels DMR (avant : le champ « My ID » du canal, partagé
  avec le dPMR). « My ID » disparaît de l'éditeur de canal DMR.
- Menu DMR (sur le modèle du TETRA) : DMR ID, Moni CC, Moni TG,
  Contacts (32 : ID, Groupe/Privé, Nom, Supprimer), RX lists (8 : nom
  + talkgroups cochés, Supprimer en bas de la liste).
- Éditeur de canal DMR : TG/ID (haut/bas = contacts, le type d'appel
  suit ; chiffres = saisie directe), Call, CC, TS, RX list (stockée dans
  l'octet RAN du canal, inutilisé en DMR). Les IDs dPMR se saisissent
  aussi chiffre par chiffre, sans multi-tap.
- Filtre en réception (hors mode Auto, qui reste gelé et prend tout) :
  sans Moni CC, une autre colour code est ignorée (slot type et EMB) ;
  sans Moni TG, un appel de groupe n'est entendu que pour le TG du canal
  ou un TG de sa liste, un appel privé que pour le DMR ID ; la voix
  attend le LC (≈ 240 ms de plus en entrée tardive). Par défaut :
  Moni CC off, Moni TG on (comportement d'avant pour les TG).
- Affichage : noms des contacts (« F4ABC > France »), sinon les numéros.
- Stockage C62 version 7 (v4 à v6 migrées, réglages DMR par défaut),
  la place des deux copies en flash ne bouge pas.
- Banc : Moni TG 144/144 ; TG du canal 144/144, autre TG 0 ; CC 2 contre
  1 : 0 ; privé pour un autre ID : 0 ; NXDN, C4FM, D-STAR, Auto
  inchangés. Build OK (FLASH 65,7 %, RAM 77,6 %).
- Reste : artefacts audio en réception DMR sur la C62 (attente des
  lignes console « dv rx: DMR end of call … »).

**9/12 (1), demandes de Laurent avant les tests.**
- Label du canal : le curseur se place après le dernier caractère, une
  touche ajoute au lieu de remplacer.
- Fréquences dans l'éditeur de canal : Entrée valide les chiffres déjà
  tapés, les zéros manquants sont ajoutés (comme sur le VFO).
- Mode Auto (dégelé pour ces demandes) :
  - FM muette tant que ce n'est pas de la FM : il faut 500 ms de
    porteuse sans aucune sync numérique (D-STAR, NXDN, C4FM, DMR) avant
    d'ouvrir l'audio. Banc : 0 trame FM entendue avant le verrouillage
    en D-STAR, NXDN et DMR, en début d'appel et en entrée tardive
    (C4FM : le signal de banc a des trous, pas représentatif) ; FM voix
    ouverte à 0,5 s, aucune fausse détection numérique sur 20 s de voix.
  - Dernier mode entendu sur la fréquence gardé : il s'ouvre dès sa
    première sync, sans attendre la confirmation (LC DMR, en-tête
    D-STAR…), FM en 100 ms ; la détection des autres modes continue.
    Banc : après un appel numérique, 10 s de voix FM puis 30 s de bruit
    porteuse ouverte : aucun faux verrouillage.
  - Réglages détectés gardés jusqu'à un autre mode ou un changement de
    fréquence : D-STAR RPT1/RPT2 de l'en-tête (inversés s'ils viennent
    de la sortie d'un relais, passerelle G en RPT1) et UR CQCQCQ ; NXDN
    RAN et groupe ; C4FM DG-ID (RX et TX) ; DMR CC, TS (sync directe ou
    CACH) et TG, ou l'appelant pour un appel privé.
  - PTT en Auto : la radio émet dans le mode détecté avec ces réglages
    (bascule de mode le temps du PTT). Rien de détecté : pas d'émission.
  - Enregistrer le VFO Auto dans un canal : le canal prend le mode
    détecté et ses réglages.
- Build OK (FLASH 65,8 %, RAM 77,6 %). Non flashé.

**9/12 (2), labels de canal longs (demande de Laurent).** Un label trop
large pour l'écran était coupé. Il passe d'abord en police plus petite
(jusqu'à 8 pt) ; s'il ne tient toujours pas, il défile d'un caractère
toutes les 350 ms, avec une pause à chaque bout (écran principal et
panneaux du dual watch). Build OK (FLASH 65,8 %, RAM 77,6 %). Non flashé.

**9/12 (3), flash.** Firmware af45f0e3 flashé et vérifié (DMR ID,
contacts, listes, Moni ; Auto répond/enregistre ; label ; fréquences ;
labels longs). Premier démarrage : migration du stockage en v7 (réglages
DMR par défaut, le reste conservé).

**9/12 (4), analyseur de spectre (branche ui-refonte, étape 1 de la
refonte de l'interface).** P1/P2 agissent au relâchement : appui court =
1 pas ; appui long (0,7 s) = saut de N pas (15 par défaut, réglable de 2
à 50), répété toutes les 400 ms tant que la touche reste enfoncée ; un
saut près d'un bord de bande s'arrête au bord. `#` fait défiler le
nombre de colonnes (19, 39, 79, 159 ; 79 par défaut), gardé dans les
réglages. Réglages > Radio : « Spectrum Cols » et « Spectrum Jump ». La
ligne du bas affiche x19…x159 entre le pas et SCAN/HOLD. Stockage C62
v8 : les deux réglages sont ajoutés en fin d'image, une image v7 est
reprise telle quelle avec ces valeurs par défaut. Build OK (FLASH 66,0 %,
RAM 79,2 %). Émulateur OK. Non flashé.

**9/12 (5), header compact (branche ui-refonte, étape 2).** Réglages >
Affichage > « Header » : Complet (défaut, rien ne change) ou Compact.
En Compact, sur les écrans VFO et mémoire : une barre de 11 px en haut
avec le mode (FM, NFM, AM, USB, LSB, DMR, NXDN, C4FM, DSTR, dPMR, M17,
TETRA, AUTO ; en bleu ou orange selon le VFO édité en dual watch), un
S-mètre de 8 barres (blanc jusqu'à S9, rouge au-delà), la valeur (S0…S9,
S9+10…), le squelch en trait jaune sous les barres (FM, AM, SSB, D-STAR,
NXDN, C4FM, dPMR, Auto), le verrou et la batterie. Le S-mètre du bas
disparaît ; la place revient au VFO (dual watch : panneaux de 41 à 57
px). Menus, spectre et menu macro gardent l'affichage complet. Stockage
C62 v8 : la fin des réglages a maintenant une taille fixe de 32 octets
(pas de nouvelle version pour les réglages suivants). Build OK (FLASH
66,1 %, RAM 79,2 %). Émulateur OK. Non flashé.

**9/12 (6), dual watch plus lisible (branche ui-refonte, étape 3).**
Affichage seulement. Le VFO qui a le PTT (VFO édité) porte un liseré
orange de 3 px à gauche et sa lettre en orange ; l'autre est en gris.
Le VFO écouté à l'instant (squelch ouvert ou trame numérique) a un fond
vert sombre et la puce RX. La surbrillance bleue de l'ancien VFO édité
disparaît. Header Compact : un carré A/B à côté du badge de mode montre
le côté que le récepteur écoute (vert quand il reçoit). Panneaux en
Compact sur 3 lignes : lettre, mode et nom (n° + label, ou VFO) ;
fréquence en grand ; décalage (+7.6 MHz) et tonalité en analogique, ou
TS/CC/TG, RAN, DG-ID, CAN en numérique (ligne vide si rien). En Full,
le rendu est gardé, avec le liseré et le fond RX en plus. Build OK
(FLASH 66,2 %, RAM 79,2 %). Émulateur OK. Non flashé.

**9/12 (7), carte « appelant » (branche ui-refonte, étape 4).** Affichage
seulement : les décodeurs et dv_link.c ne changent pas. Pendant un appel
D-STAR, NXDN, C4FM, dPMR, DMR (et Auto), l'ancien écran de texte est
remplacé par une carte au liseré de la couleur du mode (DMR violet, NXDN
vert, C4FM cyan, D-STAR jaune, dPMR bleu) : indicatif ou ID en grand avec
la durée de l'appel, nom (nom de contact DMR « INDICATIF Nom »),
destination (« > TG 208 », « > ID 5678 », « > CQCQCQ »), puis une ligne
de puces (DMR TS/CC/ID/Private, NXDN RAN/48-96/SRC, C4FM DG-ID, D-STAR
UR/R1/R2, dPMR appelé). Full et Compact : carte entre le header et le
bas ; Compact en dual watch : carte dans le panneau du côté reçu. M17 et
TETRA gardent leur écran d'appel. Après l'appel, en VFO seul, une ligne
« dernier entendu » (texte du décodeur et âge) reste une heure sous la
fréquence. Émulateur : commande `call DMR F4ALT > TG208` / `call off`.
Build OK (FLASH 66,6 %, RAM 79,3 %). Non flashé, pas testé sur l'air.

**9/12 (8), base de contacts : étude (branche ui-refonte, étape 5a).**
Le C62 n'a que la flash interne de 4 Mio (pas de flash SPI : spi1 sert à
l'écran). Seule place libre : `storage_partition` (0x2B0000, 640 Kio),
dont les réglages utilisent moins de 40 Kio. Découpage retenu : réglages
0x2B0000 (64 Kio, inchangés), journal des modifications faites sur le
poste 0x2C0000 (16 Kio, deux banques de 8 Kio), image des contacts
importés 0x2C4000 (560 Kio, soit 13 032 contacts avec l'index des
indicatifs). Pas de xmodem sur le C62 (backup.c est pour les W25Qx) :
l'import passe par cskburn, comme le codeplug CHIRP. Attention :
`c62_chirp.py import` sans `--from` efface aussi les contacts.

**9/12 (9), base de contacts : format et outil (étape 5b).**
`scripts/c62_contacts.py build contacts.csv contacts.bin` lit le CSV
AnyTone « Digital Contact List » (colonne `Mode` en option : DMR par
défaut, NXDN, dPMR, YSF, DSTAR, M17, TETRA) et écrit l'image à flasher à
0x2C0000 (journal vidé puis image). Fiches de 42 octets triées par
(mode, ID) : ID 4, mode 1, drapeaux 1 (groupe, alerte), indicatif 8, nom
16, ville 12 ; puis un index des indicatifs (2 octets par fiche) ; en-tête
32 octets avec CRC-32. Taille : 10 000 contacts = 440 032 octets ;
50 000 = 2 200 032 octets, trop pour le C62 (13 032 au plus).
`export` relit un dump et applique les modifications du poste. Tests :
`python3 scripts/test_c62_contacts.py`, 10 tests OK. Rien envoyé au poste.

**9/12 (10), base de contacts : firmware (étape 5c).** Module
`openrtx/src/core/contacts.c` : recherche par (mode, ID) par dichotomie
dans l'image, par indicatif via l'index. Les contacts ajoutés, modifiés
ou supprimés sur le poste forment une surcouche de 96 entrées au plus,
écrite dans un journal (deux banques de 8 Kio à 0x2C0000, une entrée de
48 octets par modification, compactage dans l'autre banque quand la
banque est pleine, en-tête écrit en dernier) et rejouée au démarrage :
les modifications survivent à un redémarrage et à un nouvel import fait
avec `--keep-journal`. Au-delà de 96, le poste refuse (« 96 edits max »).
Menu > Contacts : liste (modifiés d'abord), recherche par indicatif au
clavier, fiche (OK édite, P2 supprime après confirmation, haut/bas pour
passer au suivant), P1 ajoute. Carte appelant : indicatif, « nom,
ville » et nom du TG ou du correspondant depuis la base ; les 32
contacts DMR du poste restent prioritaires. Sur l'écran VFO/mémoire
avec la ligne « dernier entendu », OK s'ouvre au relâchement et un appui
long OK crée (ou ouvre) le contact de la station entendue. Émulateur :
`contacts.bin` et `contacts_journal.bin` dans `$XDG_STATE_HOME/OpenRTX/`,
commande `hold KEY [ms]` pour les appuis longs. Tests C (Catch2) :
`Contacts Test`, 8 cas.

**9/12 (11), base de contacts : builds et captures (étape 5d).** Build
C62 OK (FLASH 67,5 %, RAM 81,3 % : +2 points pour la surcouche de 96
contacts en RAM). Émulateur OK avec une image de 10 000 contacts
(456 416 octets avec le journal vidé) : cartes d'appel DMR, NXDN,
D-STAR avec noms et TG, appui long OK sur « dernier entendu », liste,
recherche, fiche, édition, suppression, et contact retrouvé après
redémarrage ; `export` relit le journal écrit par l'émulateur. Tests :
`Contacts Test` 8 cas OK, `test_c62_contacts.py` 10 tests OK. Captures
dans `captures/contacts/`. Non flashé, rien écrit sur le poste.

**9/12 (12), identités nommées (étape 6).** Une identité porte un
libellé, l'indicatif (MY D-STAR, source C4FM), le suffixe D-STAR, l'ID
DMR, la source NXDN, l'ID dPMR et un ISSI TETRA ; 8 au plus, une par
défaut. Au premier démarrage, les valeurs globales deviennent
l'identité 1 « Default » : rien ne change à l'émission. Chaque canal a
un champ `identity` (0 = défaut), placé en fin de `channel_t` ; sur le
C62 il est rangé hors de l'image des canaux, dans une zone à part de la
partition (0x2BC000, deux pages de 4 Kio avec CRC, table des identités
+ identité des 64 canaux et des deux VFO), ce qui laisse intacts les
emplacements de réglages et toutes les versions d'image déjà écrites.
Émission (threads.c, seul endroit où les modes lisent leurs adresses) :
valeur propre du canal (source NXDN, ID dPMR non nuls), puis identité
du canal, puis identité par défaut. NXDN : source ; dPMR : ID propre ;
DMR : ID source ; D-STAR : MY et suffixe ; C4FM : source. M17 garde
l'indicatif des réglages (= celui de l'identité par défaut, tenus à
jour ensemble) et TETRA l'ISSI du canal : leur code n'est pas touché.
Pas d'alias DMR à l'émission dans le firmware, donc pas de champ.
Écrans : Menu > Identities (étoile sur la défaut, OK fiche, # défaut,
P1 ajoute, P2 supprime après confirmation, refus pour la défaut et pour
une identité utilisée avec le nombre de canaux), fiche une ligne par
champ (gris = valeur prise de la défaut), ligne Identity dans l'éditeur
de canal (D-STAR, NXDN, dPMR, C4FM, DMR, Auto). Pas de ligne PTT en bas
de l'écran principal : rien n'y est ajouté. Au passage, l'éditeur de
canal compte ses lignes depuis la liste des champs (les canaux DMR
n'affichaient pas toutes les leurs). `c62_chirp.py` : colonne
`Identity`, lecture des images v4 à v8 aux emplacements actuels (l'export
d'un dump du firmware actuel échouait), `--from` garde le reste du dump
(contacts compris). Émulateur : `identities.bin`, version de codeplug
0.3 (un ancien `default.rtxc` est recréé). Tests : `Identity Test`
(Catch2, 4 cas, résolution et migration), `test_c62_chirp.py` 8 tests.
Build C62 OK (FLASH 68,1 %, RAM 81,8 %). Captures dans
`captures/identites/`. Non flashé, rien écrit sur le poste.

**9/12 (13), style Moderne (étape 7).** Réglages > Affichage > Style :
Classique (par défaut) ou Moderne, gardé dans la queue des réglages
(0 = Classique sur une ancienne image). Toutes les couleurs de l'IHM
viennent d'une seule table par style (`ui_theme.c`). Classique est
identique au pixel près à l'avant-étape (comparé à l'émulateur sur
accueil, carte appelant, menu, réglages, contacts, identités, dual
watch). Moderne : header compact sauf si Header a été choisi dans le
menu ; badges et liserés à la couleur du mode (DMR violet, NXDN vert,
C4FM cyan, D-STAR jaune, M17 rose, dPMR bleu, TETRA brique, FM gris) ;
orange pour le côté PTT et le focus, rouge pour TX ; menus avec titre
dans une barre de 11 px et ligne choisie marquée d'un liseré orange de
3 px sur fond sombre teinté ; aucun gris de texte sous #9A9A9A.
Écrans TETRA, M17 et spectre : couleurs seulement. Build C62 OK
(FLASH 68,2 %, RAM 81,8 %). Planche : `captures/moderne/planche.png`.
Non flashé.

**9/12 (14), flash de ui-refonte (0235b6b0) sur le C62.** Sauvegarde
complète avant écriture : `/home/laurent/c62/backup_avant_ui_20261209-1930.bin`,
4 194 304 octets, lue deux fois, sha256 identiques
(b5ae2dfb142aaf3d6d290f8f63134869952adbfb449d2fdff7c0146e303ee306).
Écrit avec `cskburn --verify-all` : `dsp_firmware.bin` à 0x100000
(md5 aeadbc2d…) et `zephyr.bin` à 0x000000 (md5 8662ac05…), md5 relus
sur le poste identiques aux fichiers. Copies des images flashées dans
`/home/laurent/c62/flash_ui_20261209/`. Stockage (0x2B0000+) non touché.
Essais sur le poste à venir.

**9/12 (15), retours de Laurent après le premier essai (non flashé).**
- Ch Display à nouveau respecté en dual watch : le panneau compact
  affichait toujours numéro + nom et fréquence (9a7e97fe).
- TETRA, écran mémoire seul : le label du canal à côté de la puce du
  numéro, sauf Ch Display = Freq (60bf9ebb).
- Spectre, nouvelles touches (df99ed93) : Menu/OK sort avec le VFO sur
  le centre, Esc revient à la fréquence de départ, 5 annule tout depuis
  le lancement, P1/P2 colonnes, 1/3 et flèches/molette 1 colonne, 4/6
  le saut (maintenu : répété), 7/9 pas plus fin/plus large, 2/8 plage
  verticale 80/60/40/20 dB (sous 80, plancher juste sous la colonne la
  plus calme, grille de 5 dB), # écoute.
- Spectre lancé depuis un canal mémoire (08c1ac93, df99ed93) : une
  colonne par canal valide de la banque (ou de tous les canaux),
  centrée, cyclique ; moins de canaux que de colonnes → chaque canal
  une fois, barres élargies, colonne gauche vide si le nombre est pair.
  OK choisit le canal au centre, Esc revient au canal de départ.
- FM : ligne Bandwidth (Narrow 12,5 / Wide 25 kHz) dans Settings > FM
  et dans l'éditeur de canal (86745ced). Le C62 change le filtre RX
  (BK4819 REG_43) ; la déviation TX FM reste celle d'avant (non changée
  par la largeur, à vérifier à l'écoute).
Build C62 OK (FLASH 68,4 %, RAM 82,7 %). Captures dans
`captures/retours/`.

**9/12 (16), scan mémoire / VFO en single watch (non flashé).**
Conception : `/home/laurent/c62/scan-conception.md`. Réglages par défaut
dans des constantes de `openrtx/include/core/scan.h` (reprise 5 s, arrêt
sur signal valide, ±1 MHz au pas du VFO, fenêtres de confirmation
150/300/600 ms).
- Liste mémoire partagée spectre/scan (839adacd).
- Moteur de scan (ab15f5d9) : lots de 16 fréquences sondés par RSSI
  (balayage table du spectre), candidat chargé comme vrai canal et
  confirmé comme l'activité du dual watch (squelch+tonalité, synchro
  numérique, LSF M17) ; décodeurs non modifiés. TETRA exclu. Pendant le
  scan, le canal sauvegardé reste celui de départ. Test Catch2
  « Scan Test » (8 cas).
- Interface (f8c8ece9) : appui long * lance/arrête, Esc retour au
  départ, OK garde le canal, ▲▼/molette suivant, P2 ignore le canal
  jusqu'à la fin du scan ; puce SCAN (orange balayage, verte signal,
  grise confirmation ou décompte). PTT pendant le défilement : retour
  au canal de départ, émission dessus, reprise 5 s après.
Pas encore en dual watch ni dans le menu. Build C62 OK (FLASH 68,7 %,
RAM 82,9 %). Captures `captures/retours/E_scan_*.png`.

**9/12 (17), scan en dual watch et Menu > Scan (non flashé).**
- Dual watch (0cb1cb85) : le scan tourne sur le côté focalisé, qui
  prend le récepteur ; l'autre côté reçoit une fenêtre après chaque lot
  de 16 sondes (150 ms analogique, 400 ms numérique), et une toutes les
  « DW hold » quand le canal arrêté est silencieux. Dès qu'il est actif
  il garde le récepteur, puis encore « DW hold » après sa dernière
  activité. PTT pendant une fenêtre : retour au côté scanné (canal
  arrêté s'il y en a un, sinon canal de départ). Le basculement propre
  du dual watch est suspendu pendant le scan. Puce SCAN sur le panneau
  scanné. Scan Test : 13 cas.
- Menu > Scan (3f3b3905) : « Start scan » (revient à l'écran principal
  et lance le scan) et trois réglages gardés dans la zone fixe C62
  (5 bits libres après header_set, 0 = défaut) : arrêt sur Signal
  (défaut) ou Carrier ; reprise 5 s (défaut), 2 s ou Never ; plage VFO
  ±1 MHz (défaut), ±5 MHz ou Band (28, 50, 144, 430, 1240 MHz ; ±5 MHz
  hors bande), bornée à ce que le récepteur accepte et à 1024 pas.
  Chaînes EN/ES ajoutées en fin de table.
Build C62 OK (FLASH 68,9 %, RAM 82,9 %). Émulateur : scénarios
single, dual, PTT et menu, aussi sous AddressSanitizer (propre).
Captures `captures/retours/E_scan_dual_watch.png`, `E_scan_menu.png`.
Tests : Scan, Identity, Contacts, YSF OK ; les autres tests unitaires
ne compilent plus depuis 68273360 / 9480ba6a (ui.c sans CONFIG_TETRA),
antérieur à ce travail.

**10/12 (18), navigation dans les menus et les canaux (non flashé).**
- G (4c7b5508) : menu vide au retour. Cause : le défilement des listes
  vient de `menu_selected`, qui n'était pas remis à jour en changeant
  d'écran (ouvrir le menu après avoir chargé le canal 21 depuis la
  liste → Menu vide). Un seul point, à chaque changement d'écran :
  chaque liste garde sa ligne, un menu ouvert depuis l'écran principal
  repart en haut, Esc revient sur la ligne quittée. Le prompt de
  suppression revient à la liste sans écraser l'écran principal de
  retour.
- H (6728619f) : appui long ▲▼ dans Channels, Banks, Contacts : saut
  de 15, répété toutes les 400 ms tant que la touche est tenue, arrêt
  en début/fin de liste.
- I (8ef073a3) : saisie du numéro. Listes Channels/Banks : chiffres
  cumulés à moins de 1,5 s, la ligne suit, « No CH n » au-delà de la
  fin. Écran principal, côté focalisé en mémoire (single ou dual
  watch) : bulle « CH n_ », chargement 1,5 s après le dernier chiffre
  ou sur OK, Esc annule, canal absent → le plus proche + « No CH n ».
  Côté VFO : saisie de fréquence inchangée ; appui long 5 : spectre.
  Contacts : chiffres laissés à la recherche par nom.
Build C62 OK (FLASH 69,0 %, RAM 83,0 %). Captures
`captures/navigation/`.
- (0e1eab16) Dual watch, écran mémoire, focus sur le côté VFO : les chiffres
  ouvrent la saisie de fréquence de ce côté (5 au relâchement, appui
  long 5 = spectre). L'écran de saisie montre la fréquence TX du côté
  édité, plus celle du côté à l'écoute.

**10/12 (19), C4FM : « --- » à la place de l'indicatif (non flashé).**
Cause : le décodeur (`dv_link.c`, `pull_ysf`) ne prend l'indicatif
source que dans l'en-tête (FI = header, CSD1 octets 10..19). Entrée
tardive ou en-tête perdu (relais faible) : le texte publié reste
« dg<n> », que la carte affichait « --- ». UI (bce26c26) : la carte montre
« DG-ID n » et « No callsign yet », remplacés par l'indicatif dès qu'il
arrive. Correctif décodeur décrit au coordinateur, non fait (travail en
cours sur dv_link.c). Capture `captures/retours/C4FM_carte_dgid.png`.

**10/12 (20), squelch en numérique (01e4c038) et indicatif C4FM (3d5d0102).**
Étude : les récepteurs numériques hors Auto (D-STAR, NXDN, dPMR, C4FM,
DMR, M17, TETRA) n'utilisent pas le niveau de squelch. Ils décodent en
permanence et ne jouent que ce qu'ils décodent. Seuls OpMode_FM (FM, AM,
BLU) et le mode Auto (`auto_carrier` dans dv_link.c) lisent sqlLevel.
Le squelch était seulement affiché sur les barres et réglable par les
flèches du menu macro. UI : `ui_modeHasSquelch()` ; en numérique hors
Auto, pas de barre de squelch ni de trait jaune, et les flèches macro ne
changent plus le niveau FM. Le correctif décodeur C4FM 543b2f3e est
reporté par cherry-pick (3d5d0102) : indicatif lu aussi dans les trames
de communication.

**10/12 (21), scan des canaux numériques faibles (84d40267, non flashé).**
Pour un canal numérique hors Auto, la sonde du scan prend comme seuil le
plancher de bruit du balayage + 6 dB, borné entre -122 dBm et le seuil
FM ; sans plancher connu, min(seuil FM, -118 dBm). Plancher : quart bas
de chaque lot d'au moins 4 mesures, lissé. Constantes dans scan.h, cas
ajoutés au Scan Test (96 assertions, 17 cas).

**10/12 (22), retours J à M (non flashé).**
- J (f98f539b) : l'éditeur de canal affiche « DMR » au lieu de « ? ».
  Les autres modes de la liste (FM, AM, USB, LSB, M17, TETRA, Auto,
  D-STAR, NXDN, dPMR, C4FM) avaient déjà leur libellé.
- K (878d4c5e) : après la suppression d'un canal, on reste dans
  Menu > Channels, sur la ligne suivante (la précédente pour la
  dernière). Si le canal supprimé était à l'écoute, le poste passe en
  VFO sans quitter la liste.
- L (23f2aeb0, 747d08c2) : éclair jaune à gauche de la batterie, header
  Full et Compact, icône ou pourcentage, quand le chargeur est branché.
  Le C62 détecte la charge sur l'ADC1 à chaque lecture de la batterie.
  Commande « charging » dans l'émulateur.
- M (e9611a3a, 34b83102) : l'écoute du spectre (#) se fait dans le mode
  du VFO de départ ou du canal mémoire du centre (AM, USB, LSB, sinon
  FM) ; le balayage reste en FM. En HOLD, la colonne du centre suit le
  niveau reçu, et l'étiquette affiche HOLD AM / USB / LSB.

**10/12 (23), retours N et O, carte D-STAR (non flashé).**
- Carte D-STAR (4c5b70d1, d9607d50, 0b4612d7) : lue sur les champs
  publiés par le décodeur. « MY/SFX » en gros, « RPT1 > RPT2 » dessous,
  puis le message des données lentes en gris clair, puis « > UR ». Si la
  place manque, le message passe avant la ligne UR. Commande `call` de
  l'émulateur : `my= sfx= ur= r1= r2= msg=` (cecd37ab).
- N (8de9220c) : barre de progression sous les puces pendant un scan
  (mémoire et VFO), sur le panneau actif en dual watch.
- O, plages de scan VFO (886b1395, cf38f293, 992791f1, 714caf0d) :
  - plus de limite à ±1 MHz : avec la plage par défaut None, le scan VFO
    couvre toute la bande que le récepteur accepte autour du VFO, puis
    repart du début. Listes jusqu'à 65535 pas ; les fréquences hors
    réception ne sont pas sondées ;
  - Menu > Scan > Ranges : jusqu'à 16 plages nommées (10 caractères,
    borne basse, borne haute, pas : celui du VFO ou un pas fixe).
    Préremplies : 2 m, 70 cm, Air (118-137), PMR446, Marine VHF. OK
    édite, P1 ajoute, P2 supprime, # fait la plage par défaut ;
  - Menu > Scan > Default range (ancien « VFO range ») : None ou une
    plage ;
  - pendant un scan VFO, P1/P2 passent à la plage précédente/suivante
    (None compris), bulle avec son nom 1,5 s. L'exclusion d'une
    fréquence passe sur # en scan VFO (P2 l'exclut toujours en scan
    mémoire) ;
  - stockage C62 : 2 pages de 4 Ko à 0xE000 de la partition (magic
    OSL1, séquence, longueur, CRC), la zone pourra grandir pour les
    banques (P). Émulateur : scan_ranges.bin.
- Tests : Scan Test 105 assertions / 18 cas, Scan Ranges Test 28 / 4,
  YSF, Contacts, Identity OK. Build C62 OK (FLASH 69,8 %, RAM 83,8 %).

**10/12 (24), retour P : banques et Skip scan (non flashé).**
- Banques faites sur le poste (b8ce17ce, c55ebfb1, 23a36e34, f5bc3947,
  bc801708) : jusqu'à 10 banques nommées (10 caractères). Un canal peut
  être dans plusieurs banques. Stockées avec les plages (zone 0xE000,
  688 octets avec CRC ; une zone de la version précédente se lit sans
  banque).
  - Menu > Banks : « All channels » puis les banques. OK utilise la
    banque (comme avant), # l'édite (label, puis les canaux à cocher),
    P1 en crée une, P2 la supprime (les canaux restent).
  - Éditeur de canal : ligne Banks (liste de banques à cocher) et ligne
    Skip scan (Yes/No), enregistrées avec Save.
  - Skip scan : le canal est sauté par le scan mémoire et par le
    spectre mémoire.
  - Pendant un scan mémoire, P1 passe à la banque suivante (All channels
    compris, banques vides sautées), avec une bulle ; elle devient la
    banque de Menu > Banks. P2 exclut toujours le canal tenu.
  - Dans une banque, la pastille montre le numéro du canal, plus la
    position dans la banque, et les réglages changés sur l'écran
    principal sont écrits sur le bon canal.
  - Correction au passage : sur le C62, le scan « All channels »
    s'arrêtait au premier emplacement vide (23a36e34).
- CSV CHIRP (42403b8f) : colonnes Skip (« S » comme CHIRP) et Banks
  (labels séparés par « ; »). À l'import, sans ces colonnes, les valeurs
  du dump (--from) restent. Banques inconnues créées.
- Tests : Scan Banks Test (24 assertions / 3 cas), aller-retour CSV
  import/export avec et sans colonnes, émulateur (création, cases,
  éditeur, P1 en scan). Build C62 OK (FLASH 70,3 %, RAM 84,3 %).

**10/12 (25), Q : étude du scan TETRA (pas de code).**
- Aujourd'hui le scan saute les canaux TETRA (`keep_for_scan`), et le
  scan VFO refuse de démarrer en mode T : la porteuse de contrôle d'une
  cellule TMO ne s'éteint jamais, un arrêt sur RSSI resterait bloqué.
- Ce que TETRA expose déjà en lecture (`tetra_getStatus`) : sync, dmo,
  cell (MCC, MNC, colour code), sysinfo (LA, fréquence descendante),
  chiffrement air, call, callGroup, callEncrypted, voice (trafic vu
  dans la dernière seconde), callId, callDst, talker, dernier SDS ;
  `tetra_getDiag` : verrouillages, blocs CRC bons, salves DMO. Le dual
  watch se sert déjà de `voice` seul.
- Détection proposée :
  - DMO : il n'y a de porteuse que pendant un appel. Le balayage RSSI
    reste valable ; confirmation par sync + dmo + (call ou voice).
  - TMO : ignorer le RSSI. Le scan passe en écoute de chaque canal T
    pendant une fenêtre (1,5 à 2 s, le temps de se caler sur la
    cellule), et ne s'arrête que si un appel démarre ou si du trafic
    passe (call && voice), éventuellement limité aux groupes de la
    liste du canal (callDst). Sinon canal suivant, sans exclusion. La
    reprise suit le réglage Resume, mesuré sur la fin du trafic.
- À ajouter côté décodeur :
  - un compteur d'appels (incrémenté à chaque D-SETUP / D-CONNECT /
    début d'appel DMO), pour ne pas rater un appel court entre deux
    lectures ;
  - le tick du dernier trafic (au lieu du seul booléen voice) ;
  - la fréquence (ou un numéro de réglage) sur laquelle le statut a été
    obtenu, ou un reset garanti à chaque changement de fréquence, pour
    ne pas agir sur l'état du canal précédent ;
  - la porteuse et le slot alloués à l'appel, et si le décodeur les
    suit : sans cela, un appel sur une autre porteuse de la cellule se
    voit à l'établissement mais pas en trafic ;
  - « appel pour nous » (groupe de la liste du canal), calculé dans le
    décodeur.

**14/12 (51), saisie clavier étendue à M17 et TETRA (non flashé).**
- Laurent lève la restriction pour ce lot : CAN M17 (Réglages > Numérique
  > M17 et éditeur de canal) tapable 0 à 15 ; ISSI et GSSI TETRA (déjà
  au clavier) prennent Haut/Bas et la bulle « Max 16777215 ». Interface
  seule, modems inchangés.
- Dossier `~/c62/flash_ui_20261214-0947` (remplace flash_ui_20261214-0945). FLASH 808 664 o.

**14/12 (50), saisie clavier des champs numériques, carte P25 (non flashé).**
- Demande de Laurent : pouvoir taper au clavier les ID (DG-ID C4FM RX/TX
  et tous les champs numériques), flèches gardées.
- Module commun `ui_numedit` (`fb3db735`, test « Num Edit Test ») : un
  chiffre remplace la valeur puis s'ajoute ; au-delà du max, refusé avec
  une bulle « Max … » ; Entrée refuse sous le min (« Min 1 » pour un TG) ;
  Échap remet la valeur d'avant ; Haut/Bas repart d'un nouveau nombre.
- Branché partout (`e1f0ac5a`) : Réglages > Numérique (RAN et ID appelé
  NXDN, DG-ID C4FM RX/TX, CC et TG DMR, NAC et TG P25) et éditeur de canal
  (RAN/ID NXDN, DG-ID C4FM, CC et TG DMR). Nouveaux au clavier : DG-ID et
  CC DMR de l'éditeur. Bulle visible sur tous les écrans. Hors champ :
  menu rapide (ses touches sont les chiffres), M17 et TETRA (gelés),
  identités (déjà au clavier).
- Carte P25 : chemin relu (6ec38bcd, sur le poste depuis 383afad9) ; VFO,
  canal, scan et double veille passent par `_ui_callShown` → état P25.
- Dossier `~/c62/flash_ui_20261214-0945` (remplace flash_ui_20261214-0711, déviation P25
  comprise). FLASH 808 192 o.

**14/12 (49), P25 : silence = câble, hotspot muet = déviation (non flashé).**
- Capture série (`~/c62/p25_tx_audio_20261214-0650.log`) : encodeur à
  l'heure, micro à crête ~14 / 32767 : le câble dans la prise accessoires
  coupait le micro. Sans câble, le son revient (Laurent).
- Hotspot toujours muet ; OpenWebRX lit TG 10184 pour 10200 (un bit) et
  un ID qui change : erreurs de bits sur l'air.
- Trames comparées bit à bit aux encodeurs de MMDVMHost (NID, HDU Golay
  + RS, LC LDU1 Hamming + RS, ES LDU2) : identiques ; test ajouté
  (`882a16ca`). Le codage n'est pas en cause.
- Cause trouvée : P25 absent des modes numériques du pilote C62, émis avec
  le mot de déviation M17 (0x1582, 23000 = 2400 Hz) alors que dv_link
  dimensionne pour le mot C4FM (23000 = 2700 Hz) : symboles extérieurs à
  ~1600 Hz au lieu de 1800. Mot C4FM pour P25 (`9524c11b`).
- Rappel : en P25, l'« ID » est l'ID d'unité (24 bits, ici l'ID DMR) ;
  MMDVMHost refuse en silence un ID absent de DMRIds.dat.
- Dossier `~/c62/flash_ui_20261214-0711`. FLASH 807 784 o.

**13/12 (48), P25 en émission sans son sur OpenWebRX avec 383afad9 (ouvert).**
- Retour de Laurent : OpenWebRX se déclenche et affiche le bon TG, mais
  plus de son (il en avait avec d636052d).
- d636052d..383afad9 ne touche ni dv_link, ni dv_io, ni P25Tx, ni
  mbe_codec : à réglages égaux, les trames P25 émises sont les mêmes.
  Seuls changent le NAC du VFO (threads.c) et ce qui le règle.
- Test bout à bout avec le vrai vocodeur (`8237a087`,
  `scripts/c62/p25_audio_test.sh`) : tonalité 1 kHz → IMBE → P25Tx →
  modem → récepteur → décodeur : 0 erreur, 87 % de l'énergie à 1 kHz ;
  silence codé muet. Des trames IMBE à zéro (pas d'encodeur) donneraient
  ce symptôme, mais sans encodeur le poste refuse l'émission (bip).
- Piste restante : voix remplacée par du silence codé (encodeur en
  retard, micro muet). À demander : lignes `dv tx:` du journal pendant
  une émission P25 (encode max, silence, micro), et essai A/B avec
  flash_ui_20261213-2133 aux mêmes réglages.

**13/12 (47), retours sur d636052d : carte P25, scan P25, NAC/TG du VFO, Auto DMR, liste RX VFO, slot DMR (non flashé).**
- Retour de Laurent : P25 RX ok mais sans carte, scan sans arrêt sur
  P25, hotspot muet en P25 (OpenWebRX décode), DMR scan ok, Auto DMR :
  carte puis vide sans son, pas de liste RX pour le VFO, filtre TS
  douteux.
- P25 : la carte n'était jamais dessinée (l'écran attendait dv_rx, que
  le récepteur P25 ne publie pas) ; elle suit maintenant l'état P25,
  dernier entendu compris (`6ec38bcd`). Scan : fenêtre P25 2,5 s
  (`3f3f1b8e`) ; cause non prouvée, à vérifier sur l'air.
- P25 VFO : NAC (hexa, 000 = défaut) et TG dans Réglages > Numérique >
  P25 et au menu rapide (1 NAC défaut/$293, 2/3 TG) ; le NAC du VFO est
  utilisé, un ancien ID NXDN > 12 bits vaut défaut (`f4727309`). Trames
  conformes (HDU ALGID 80 KID 0, LC 00, LDU2 ALGID 80) : à comparer avec
  la conf Pi-Star (NAC, TG, ID).
- DMR : TACT du CACH vérifié (Hamming 7,4) ; un CACH de hotspot simplex
  ne donne plus de slot au hasard (`bbaebe1b`), test « DMR Slot Test »
  qui échoue sur l'ancien code (`d0b80463`). Liste RX du canal en cours,
  VFO compris (`847227dc`).
- Auto : une fois le DMR trouvé, le récepteur du mode DMR prend l'appel
  (moniteur, tous CC/TG/slots) jusqu'à 2 s sans signal (`dfa17904`).
- Guide (`c558c677`). Build : FLASH 807 792 o, RAM 186 816 o. Octets de
  settings_t et channel_t inchangés.

**13/12 (46), retours du soir sur 4bf6dea9 : P25, DMR, scan, double veille, Auto (non flashé).**
- P25 : plus aucune réception depuis (45). Cause : le NAC est rangé dans
  le champ source NXDN, que l'identité réécrit avec son ID NXDN ; le
  filtre NAC rejetait donc tout, et l'émission sortait avec ce NAC
  (hotspot sur $293 muet). Le NAC du canal mémoire est remis après
  l'identité, un VFO entend tous les NAC et émet $293 ; ID unité = ID
  DMR (`3a261ac4`). Test : trames P25Tx sur le modem C4FM du poste,
  8 kHz → 48 kHz, décodées sans erreur avec NAC, ID, polarité normale
  (`71868cd5`). NID (BCH, polynôme 6331141367235453 octal), statut et
  déviation 1800 Hz conformes ; pas encore vérifié avec dsd-fme (absent).
- P25 : libellé « P25 NAC293 TG1234 » sur la ligne de mode, les lignes
  VFO, l'ancien menu rapide, l'éditeur ; S-mètre (`366fa669`).
- DMR : réglage « RX slot » sur le poste (octet 94 inchangé : 0 Both,
  1 TS1, 2 TS2). Both + Moni TG off = slot du canal seulement
  (`06f30a3b`). Réglages > Numérique > DMR : CC, TS, TG du canal en
  cours, VFO compris (`923568b9`). Un appel rejeté n'affiche plus rien,
  plus de « CC n » (`31c78636`).
- Scan : DMR et P25 ont 1,5 s pour nommer l'appel (600 ms ne suffisaient
  pas) ; en mode Porteuse un canal numérique tient tant que le signal
  est là (`1a3227b7`). Barre de progression sous le texte du canal
  (`1790509d`).
- Double veille : un côté verrouillé sur un signal numérique est tenu
  2 s, le temps de nommer l'appel (`e5937755`).
- Auto : DMR confirmé aussi par trois syncs voix à 360 ms (avant : LC
  seulement, rare sur signal faible). Banc hôte : appels DMR bruités et
  faibles trouvés, 2 min de bruit et de tons FM sans faux DMR
  (`7e84d21b`). P25 pas ajouté à Auto (récepteur 48 kHz à part).
- Guide (`6478d2b8`). Build : FLASH 806 432 o, RAM 186 808 o.

**13/12 (45), TETRA, M17, scan, CHIRP, filtre DMR, trous de canaux, P25 TX (non flashé).**
- TETRA : label de 16 caractères par groupe (Réglages > Numérique >
  TETRA > Groupes : OK = label, OK long = GSSI, P1 label, P2 vide),
  affiché sur la carte d'appel ; ligne de debug retirée (`611ab9ed`,
  `fb9b0688`).
- M17 et TETRA sur la carte d'appel moderne (`fb9b0688`).
- Scan et double veille : DMR, P25 et TETRA s'arrêtent sur un signal
  (`b9ac67ae`, `aef2c219`). En mode Signal, DMR ne s'arrête que sur un
  appel qui passe le filtre CC/TG, C4FM sur le DG-ID du canal, P25 sur
  son NAC ; Porteuse s'arrête sur tout (`74d9da21`, `6b1ee0a4`).
- Filtre DMR : la voix ne vérifiait que CC et slot, l'autre TG
  s'entendait avec Moni TG off. Elle suit maintenant l'appel affiché ;
  entrée tardive muette jusqu'au LC ; CC inconnu muet si Moni CC off
  (`284fe141`, test `d6f73039`).
- Canaux : Haut/Bas sautent les emplacements vides (bouclage, double
  veille, banque) ; un numéro vide affiche `CH n empty` (`32914882`,
  test `bd190582` avec les canaux 1, 2, 5, 9).
- CHIRP : tous les modes (DIG + OpenMode pour M17/TETRA/dPMR), champs
  numériques par canal, onglet Réglages (radio, numérique, contacts et
  listes DMR, groupes et listes TETRA, identités, banques, plages de
  scan), aller-retour sans perte vérifié sur le dump du 09/12 et sur des
  octets aléatoires (`21a74191`, `5a76a88d`, `81683957`). L'ancien pilote
  effaçait les données numériques d'un canal modifié. Fichier :
  `~/c62/chirp_20261213-1210/chirp_c62_openrtx_single.py`.
- P25 : émission Phase 1 en conventionnel (HDU, LDU1/LDU2, TDULC+TDU,
  IMBE par l'encodeur C4FM VW, modem C4FM à 1800 Hz), NAC et TG par
  canal, NAC filtré en réception, réglages Suivre/Chiffrés/TG appliqués
  (ils ne l'étaient jamais), menu Réglages > Numérique > P25, carte
  d'appel (`d8241d66`, `0db0dcd4`, `6b1ee0a4`, `d0b9d25c`, test
  `c08f929f`). Émission non testée sur l'air.
- Auto : toujours D-STAR, NXDN 6.25, C4FM, DMR et FM ; P25, M17,
  TETRA et dPMR n'y sont pas.
- Guide utilisateur mis à jour (`95cfe4ee`, `88606d69`).

**13/12 (44), validations, poids du firmware, DMR RX (non flashé).**
- Validé par Laurent le 13/12 : Sonde M20 → appli Android (point 1) et
  bulles du quick menu (point 4). Le (43) a été flashé le 13/12 à 08:23
  (`caacd30d`, `~/c62/flash_ui_20261213-0906`).
- CHIRP : un seul fichier à charger, `chirp_c62_openrtx_single.py`
  (`scripts/make_chirp_module.py`, `33b3410a`), copié dans
  `~/c62/chirp_20261213/`.
- Poids : l'import Super62 ajoutait `lib/mbelib-neo` 2.6.13 (180 Ko de
  flash) alors que mbevocoder porte déjà la même API mbelib-neo (AMBE+2
  et IMBE en décision souple). Les deux étaient liés avec
  `--allow-multiple-definition` : la première définition gagnait, donc
  D-STAR/NXDN/C4FM décodaient déjà avec la copie Super62, mêlée aux
  objets de mbevocoder. DMR et P25 décodent maintenant avec mbevocoder
  ; `lib/mbelib-neo` n'est construit qu'avec `C62_DMR_TX` (éteint).
  FLASH 862 520 → 799 964 octets (-62,5 Ko), RAM -2,5 Ko, DTCM +1,5 Ko,
  PSRAM +18 Ko (`32b2cb9d`). À réécouter : DMR, P25, D-STAR, NXDN, C4FM.
- DMR RX (Super62) : jouait tout appel du bon CC et n'affichait que des
  numéros. Il applique maintenant la liste RX du canal, Moni TG et l'ID
  propre, et met les noms des contacts dans la carte d'appel
  (`4e0e7050`, `1fcd47c6`). L'émission passe toujours par `dv_io`/`dmr.c`.
- Skills c62-dmr et c62-ui mis à jour (`185329b8`).

**13/12 (43), reprise du travail de Laurent, Sonde, CHIRP, quick menu, KISS (non flashé).**
Travail non commité de Laurent (DMR RX de Super62, P25 RX, PC link et
pilote CHIRP) commité tel quel (`5af9c24d`) sur la branche
`ui-refonte-wip-laurent-20261213` ; `ui-refonte` reste sur `c639a0f0`.
Sauvegarde : `~/c62/wip_backup_20261213.tar.gz`.
- Sonde M20 : l'appli Android uv-k1-map ouvre le câble à 38 400 bauds,
  le C62 envoyait à 115 200. L'UART passe à 38 400 pendant l'appli.
- PTT : les octets du câble arrivent sur la broche du PTT et pouvaient
  faire émettre le poste. Le PTT compte comme appuyé après 30 ms bas
  sans transition ; ignoré pendant PC link et KISS.
- CHIRP : le pilote envoie 200 ms de 0x55, le poste passe seul en PC
  link (sortie par Q, C = redémarrage, 10 s sans trame, Échap). Plus
  de cskburn, DTR/RTS au repos, blocs de 4 Ko (OCPL v3), 3 essais par
  bloc. Test : `scripts/test_c62_codeplug.py` (faux poste).
- Quick menu : bulle d'environ 1 s avec la valeur choisie (TG et nom du
  contact, RAN, DG-ID, CTCSS, puissance, mode...). NXDN : 2 = TG-,
  3 = TG+, flèches = RAN-/RAN+. dPMR : 2 = ID-, 3 = ID+.
- KISS : contrôle AX.25 sans vérifier les caractères, test avec une
  trame APRSdroid WIDE1-1,WIDE2-1 ; touche 4 = débit du câble (115200,
  57600, 38400, 19200, 9600), à accorder avec APRSdroid.
- Émission DMR : toujours par dv_io (dmr.c compilé). Émulateur Linux
  réparé (état DMR Super62 sous CONFIG_DMR_RX).
- Build de diagnostic NXDN séparé : `~/c62/flash_nxdiag_20261213-0906`
  (messages NXDN sur la console à 115 200). Build normal :
  `~/c62/flash_ui_20261213-0906`.

**12/12 (42), scan mémoire sans numéro, fréquence 0,5 s (non flashé).**
Laurent : le numéro de canal défile trop vite pour être lu. En scan
mémoire, « MEM » le remplace (puce, panneaux double veille et compact)
jusqu'à l'arrêt sur un signal ou la fin du scan. La fréquence affichée
en scan VFO dure 0,5 s au lieu de 0,7 s. Vu à l'émulateur (double
veille, A en scan mémoire : « MEM FM »).

**12/12 (41), scan : « Scanning » animé (non flashé).** Demande de
Laurent : ne plus faire défiler fréquences et labels pendant le scan.
- Panneau scanné (simple, double, compact) : « Scanning » + 1 à 3
  points (350 ms), barre de progression gardée ; la place du mot ne
  bouge pas.
- Scan VFO : la fréquence atteinte 0,7 s au départ, à chaque nouveau
  MHz dans le sens du scan, au retour à l'autre bout de la plage et au
  changement de sens (Haut/Bas). Suivi par position (pas de faux
  « retour » quand le scan revient sur un candidat).
- Arrêt sur un signal : affichage normal du canal. Animation sur
  l'horloge (redessin à chaque point), pas sur les pas du scan.
- Émulateur : points, 431.000 au passage du MHz, changement de sens,
  double veille (A scanne, B éditable normalement). Retour en bout de
  plage non vu à l'émulateur (plage trop longue), même code.
- Scan mémoire : le numéro du canal en haut du panneau change encore.

**11/12 (40), C4FM Dest « vide » qui s'éditait en « hm » (non flashé).**
2e65dd4f flashé : OK. NXDN : le label venait de l'option « PTT call » de
l'AnyTone, rien à changer (le code NXDN reste).
- Cause : les champs C4FM Dest et D-STAR UR/RPT1/RPT2 sont complétés
  par des espaces, sans \0. La liste les affiche jusqu'au premier \0,
  l'éditeur montrait tous les octets : un champ « \0hm... » paraissait
  vide et s'éditait en « hm ». D'où viennent ces octets n'est pas
  établi (champ jamais écrit depuis : la disposition n'a pas changé
  depuis le 07/12 ; probablement une image plus ancienne).
- Correction : dv_text_clean (tout après le premier \0 et tout octet
  non imprimable devient espace) à la lecture de chaque canal, VFO et
  de la config numérique globale ; l'éditeur s'arrête au premier \0
  comme la liste. Test unitaire « DV Text Test ».
- Indicatifs/labels d'identité, noms de canaux et de banques, M17 Dst :
  chaînes terminées par \0, affichées et éditées pareil : pas touchés.

**11/12 (39), NXDN : label (alias) de l'AnyTone affiché (non flashé).**
Laurent : l'ID NXDN arrive bien, mais le label envoyé en plus (réglé
dans « Optional Signal ») ne s'affichait pas.
- Format retenu : alias façon Kenwood, message PROP_FORM 0x3F,
  MFID 0x68, octets 82 04, segment/nombre, 4 caractères par segment,
  14 caractères au plus (format décodé par DSD-FME sur Kenwood NX).
  Non vérifié sur une capture AnyTone : confiance moyenne.
- Réception : FACCH1 décodé (en-tête, TX_REL), superframe SACCH
  réassemblée dans l'ordre (une partie perdue ne mélange plus deux
  messages), ID et alias oubliés en fin d'appel.
- Carte d'appel : le label passe avant l'ID et le nom du contact,
  « ID nnnn » en dessous. Sans label : comme avant.
- -DC62_NXDN_DIAG=ON (off au flash) affiche sur la console les messages
  NXDN autres que VCALL, depuis un thread de plus basse priorité.
- Fins de ligne CRLF de threads.c et ui_menu.c rétablies dans les
  commits identités (ancienne pointe : ui-refonte-avant-crlf-20261211).

**11/12 (38), identités dans Digital, VFO = identité par défaut (non
flashé).** 5a89d583 flashé, OK sauf les identités. Choix de Laurent :
- Settings > Digital commence par Identities (liste, création,
  édition, # = défaut), à la place de Callsign ; la valeur affichée est
  l'indicatif de l'identité par défaut. L'entrée Identities quitte le
  menu principal. Retirés : DMR ID (page DMR), Identity NXDN, Identity
  dPMR, Identity M17 (plus de « M17 VFO »). Le reste des pages reste.
- VFO : toujours l'identité par défaut, tous modes (indicatif M17,
  D-STAR, C4FM, DMR ID, ID NXDN et dPMR). Canal mémoire : son identité,
  sinon la défaut ; la ligne Identity de l'éditeur couvre tous les modes
  numériques.
- Migration : une identité par défaut sans indicatif ou sans DMR ID
  reprend l'indicatif et le DMR ID globaux au démarrage (test unitaire).
- TETRA (ISSI) laissé tel quel (mode non touché).
- NXDN, ID de l'Anytone non affiché : la carte d'appel affiche bien
  « SRC » et « TG » quand le décodeur les donne. Le décodeur ne lit les
  ID que dans le VCALL du SACCH en supertrame (4 parties, sans CRC sur
  l'ensemble, masque jamais remis à zéro entre appels), pas dans le
  FACCH1 du début d'appel. Pas de capture NXDN sur le disque pour
  vérifier. Transmis au fil numérique, décodeur non modifié.
- Fichiers : c62/flash_ui_20261211-2122/, remplace c62/flash_ui_20261211-2047.

**11/12 (37), CTCSS RX et TX séparés (non flashé).** Éditeur de canal
(git log : « ui: channel editor sets the CTCSS for RX and TX apart ») :
lignes CTCSS TX et CTCSS RX, chacune Off ou une tonalité (Entrée puis
Haut/Bas, avec bouclage). La radio les appliquait déjà séparément
(squelch sur tonalité RX, tonalité TX) et le CHIRP les lit et écrit
déjà séparément (rToneFreq / cToneFreq, test_c62_chirp.py OK). Quick
menu inchangé : 1 encodage/décodage, 2/3 une seule tonalité pour les
deux sens. Pas de DCS : le pilote C62 ne gère que le CTCSS. Émulateur :
TX Off → 69,3, RX Off → 254,1 → 250,3. Fichiers : c62/flash_ui_20261211-2047/, remplace
c62/flash_ui_20261211-2018.

**11/12 (36), scan en fond, identité M17 (non flashé).** 0ef02a81
flashé : AM correct sur les stations normales (muet seulement avec un
5 W à côté : laissé tel quel). Retours et corrections :
- Scan en dual watch (beeca724) : * court ne fait plus que déplacer le
  focus ; le scan reste sur son VFO et continue en fond, l'autre VFO
  s'utilise normalement (fréquence, mode). Entrée garde le canal du
  scan, Échap revient au départ, depuis les deux VFO ; # long ne fait
  rien sur l'autre VFO (un seul scan), arrête sur le VFO scanné. PTT :
  émission sur le VFO actif, scan en pause puis reprise. Puce SCAN et
  barre de progression sur le panneau scanné. Sans dual watch, * court
  arrête et change de VFO comme avant.
- Recv (01f63048) : l'autre VFO n'a plus de fenêtre de 150/400 ms après
  chaque lot ; il est sondé comme un pas de scan dans chaque lot RSSI et
  ne prend le récepteur que s'il dépasse son seuil.
- Identité M17 (cef8d806) : la ligne affiche l'indicatif envoyé (étoile
  si celui de l'identité par défaut), « M17 VFO » hors VFO M17.
  Émulateur, 2 identités : *N0CALL → N0CALL → F8KXX → *N0CALL.
- Émulateur : scan banque sur A, * → B modifié (145,500 puis Haut)
  sans arrêt, * retour sur A, Échap depuis B arrête ; en Disp et Recv.
  8 tests unitaires OK (scan : sonde de l'autre VFO).
- Fichiers prêts : c62/flash_ui_20261211-2018/ (C62_AM_DIAG OFF), remplace
  c62/flash_ui_20261211-1956.

**11/12 (35), retours du flash c677368c (non flashé).** c677368c
démarre. Retours de Laurent et corrections :
- AM nettement dégradé (buzzer sur signal très fort, son moins bon
  sinon). Aucun changement du chemin AM depuis 708f0735, hormis le log
  de diagnostic C62_AM_DIAG (d1dc4f70), actif dans le build flashé : en
  AM il écrit une ligne de ~60 caractères 4 fois par seconde sur la
  console, en attente active sur l'UART (~5 ms à 115200 bauds) dans le
  thread RTX. Cause probable : l'audio prend du retard à chaque ligne.
  Le nouveau build est fait sans ce diagnostic (code AM inchangé). Si
  l'AM reste mauvais, piste suivante : le framebuffer en PSRAM
  (2c5090b7).
- Quick menu hors FM (29addf20) : trois cases fixes par ligne, valeur
  coupée à la case. Le TG DMR, qui recouvrait la puissance, n'y est plus
  (il reste sur l'écran principal). Vu à l'émulateur en DMR, NXDN, C4FM,
  dPMR, D-STAR, M17, Auto, TETRA, 2,5 W.
- Scan (8f8f27e9) : Haut / Bas fixent le sens (liste parcourue dans les
  deux sens, avec bouclage) ; sur un canal entendu le scan repart dans
  ce sens, en balayage il fait demi-tour sur place. Test unitaire ajouté.
- Disp (8b6fef9f) : le scan n'écoute plus l'autre VFO entre les lots
  (seul Recv le fait).
- * court en scan (0ef02a81) : change de VFO et relance le scan sur le
  nouveau VFO (plage ou banque), au lieu de l'arrêter. Le VFO quitté
  garde le canal où il était arrêté. Repli choisi plutôt qu'un scan en
  arrière-plan sur l'autre VFO.
- Émulateur : Bas / Haut en scan VFO, * court en Off, Disp et Recv
  (scan repris sur B), # long arrête. 8 tests unitaires OK.
- Fichiers prêts : c62/flash_ui_20261211-1956/ (C62_AM_DIAG OFF), remplace
  c62/flash_ui_20261211-1500.

**11/12 (34), * long verrouille, # long scanne (non flashé).** Choix
de Laurent (c677368c), écrans principaux :
- * court : change de VFO (inchangé ; en scan : arrêt puis bascule).
- * long : verrouille / déverrouille (bulle Locked / Unlocked, cadenas) ;
  MONI + 9 aussi. Verrouillé : seuls * long, # en FM (1750 Hz), PTT et
  MONI passent.
- # long : lance le scan (VFO : plage, canal : banque) ; en scan, arrête
  et revient au départ (avant : * long). # court en scan : saute, au
  relâchement.
- # court hors scan : destination M17, au relâchement. En émission, #
  n'est que le 1750 Hz (à l'appui) : le tenir ne copie plus le VFO et
  ne lance pas de scan (conflit corrigé).
- Copie de VFO (avant # long) : MONI + 0, bulle « A copied to B ».
- Émulateur : verrouillage (5 et Entrée ignorés), déverrouillage, scan
  par # long, saut par # court (430,0125 → 430,025), arrêt par # long
  (retour 430,000), * court, MONI + 0 (145,000 recopié sur B). Le 1750
  en émission n'est pas testable à l'émulateur (pas de PTT).
- Guide utilisateur (docs/, fil documentation) à corriger : spectre
  « # cycles the number of columns » (# gèle l'affichage), verrouillage,
  scan, copie de VFO.
- Fichiers prêts : c62/flash_ui_20261211-1500/ (c677368c, dump OFF, C62_AM_DIAG ON),
  remplace c62/flash_ui_20261211-1149.

**11/12 (33), Dual Watch OFF/Disp/Recv, puissance des canaux (non
flashé).**
- Dual Watch (453769f0) : Settings > Radio > Dual Watch prend OFF, Disp
  ou Recv. Disp (dual standby) : les deux VFO affichés, le récepteur
  reste sur le VFO qui a le focus, * déplace le focus et le récepteur.
  Recv : l'alternance d'avant. Ancien « on » (1) = Recv, Disp = 2 : pas
  de migration des réglages. Émulateur : cycle OFF → Disp → Recv → OFF,
  en Disp aucune bascule en 3,5 s, * passe sur B et y reste.
- Puissance (f456c487) : ligne Power dans l'éditeur de canal, tous
  modes, niveaux du quick menu (1 / 2,5 / 5 W). Champ power déjà stocké
  avec le canal et exporté par CHIRP (test_c62_chirp.py OK). Émulateur :
  5 W enregistré, relu à la réouverture.
- Fichiers prêts : c62/flash_ui_20261211-1149/ (f456c487, dump OFF, C62_AM_DIAG ON),
  remplace c62/flash_ui_20261211-1042. FLASH 71,50 %, RAM 67,24 %.

**11/12 (32), lot du 11/12 : scan, M17, PSRAM, AM, sonde M20, KISS TNC
(non flashé).**
- Scan en dual watch (82b9ea8b) : un appui court sur * pendant le scan
  arrête le scan et bascule de VFO ; l'appui long arrête seulement.
- M17 (073e79c1, 6571c359) : l'indicatif source vient de l'identité du
  canal (sinon celui des réglages) ; ligne Identity dans Settings > M17
  et dans l'éditeur de canal M17.
- Image d'écran en PSRAM (2c5090b7) : RAM interne 82,7 → 67,1 %. Durée
  copie / écriture des 4 premières images dans le log au démarrage
  (983abbf9), à lire au prochain flash.
- AM (d1dc4f70) : log de diagnostic C62_AM_DIAG (index et niveau AGC
  du REG_7E, RSSI, crête et écrêtages à l'entrée du codec, 4 fois par
  seconde en AM). Choix de Laurent : diagnostic d'abord, puis une seule
  correction d'après le log d'une station forte. Code AM inchangé.
- Sonde M20 (3cae2c39, 74ba9371, a8affa97, 3561d095, 85304615) :
  décodeur de l'app sondem20 du firmware UV-K1/K5 v3 (Armel F4HWN,
  Apache-2.0), à 48 kHz sur le discriminateur plat. Menu > Apps > Sonde
  M20 : ID, position, altitude, VS, HS, cap, T, RH ; Haut/Bas ±5 kHz,
  4 recentre, 6 sortie série, Esc. Trame série identique au K5 (29
  octets, AA 55 08 … xor) sur le câble à 115200 bauds, console muette
  pendant la sortie. Tests unitaires : champs, trame octet par octet,
  décodage audio 48 kHz (9580-9620 chips/s, inversé, bruit).
- KISS TNC (c00b37b1, afebf01d, 12d03633, 8722d232) : app kisstnc du
  firmware UV-K1/K5 v3 (Johan Denoyer F4WAT, démodulateur d'Armel F4HWN,
  Apache-2.0), mêmes règles (DCD, p-persistence, TXDELAY, P). Le
  modulateur écrit les tons en échantillons 48 kHz, environ 2,8 kHz
  d'excursion (mot M17). Lien KISS : câble de programmation, 115200
  bauds ; pendant l'app, GPIOA_15 passe en RX UART (le PTT ne fait rien),
  console muette, retour au PTT en sortie. Une trame de l'hôte n'est
  émise que si son champ d'adresse est AX.25. Menu > Apps > KISS TNC :
  2 trame de test vers l'hôte, 3 RX seul, Esc. Tests unitaires : FCS,
  KISS, salve, trames à travers un modèle de la réception C62 (bruit,
  préaccentuation).
- Mémoire (build du flash) : FLASH 71,47 %, RAM 67,24 %, PSRAM 50,92 %.
- Fichiers prêts : c62/flash_ui_20261211-1042/ (8722d232, dump OFF,
  C62_AM_DIAG ON).
- À vérifier sur le poste : bande passante du BK4819 pour le M20 (9600
  chips/s), excursion et niveau AFSK réels, APRSdroid avec un CH340 à
  115200 bauds, l'app Android de la sonde avec un CH340.

**11/12 (31), état au 11/12.**
- 7cb024f7 flashé le 11/12 au matin (c62/flash_ui_20261210-2251_fix) :
  le poste démarre, corrections validées par Laurent.
- Fonctionne : FM, AM, USB/LSB, D-STAR, C4FM DN, NXDN 6.25, mode
  Auto, dual watch, scan (plages, banques), quick menu, identités,
  carte d'appel plein écran.
- DMR non fonctionnel en l'état.
- À améliorer : scan TETRA mis de côté, détection AM en mode Auto,
  limite de 64 canaux, C4FM VW/V1 sans audio côté OpenWebRX, D-STAR
  instable (coupures), NXDN 12.5.

**10/12 (30), 708f0735 bloqué sur le logo, corrigé (non flashé).**
- Log série (c62/boot_fail_708f0735.log) : USAGE FAULT à 0,9 s,
  nvm_poll ← state_task (main_thread). Cause : fcb6166f demande
  « canal occupé ? » avant d'écrire, via rtx_rxSquelchOpen(), et la
  boucle d'état tourne avant que le thread radio ait fait rtx_init() :
  appel à travers un mode nul. Rien n'a été écrit en flash avant.
- Correctif 7cb024f7 : sans mode, squelch fermé. Seule fonction de rtx
  concernée (rtx_getRssi, rtx_getCurrentStatus, tetra_getStatus et
  dv_io_synced ne passent pas par le mode).
- Émulateur : appel forcé avant create_threads, FM/AM/USB/LSB/M17 :
  sans le correctif segfault, avec le correctif « pas occupé » et
  démarrage normal ; démarrage simple et dual watch avec touches dès
  le démarrage OK. Il n'a pas C4FM/D-STAR/Auto, mais le chemin fautif
  ne dépend pas du mode (aucun mode n'est encore choisi).
- Fichiers prêts : c62/flash_ui_20261210-2251_fix/ (7cb024f7, dump
  OFF). Plan B : c62/flash_ui_20261210-1819/ (d1958d92).

**10/12 (29), dual watch en édition, D-STAR, C4FM VW (non flashé).**
- Quick menu en dual watch (1dceba69, 35b7a141) : pendant le quick
  menu, un menu ou un éditeur, le récepteur passe sur le VFO édité et
  l'alternance A/B s'arrête ; elle reprend sur l'écran principal.
  Émulateur : menu ouvert sur B, BW passée à 12,5 ; aucune bascule
  pendant le menu, B garde 12,5 et A 25 après plusieurs cycles.
- D-STAR, cause principale trouvée : le dossier de build ui-refonte
  avait C62_BASEBAND_DUMP=ON et BURST=ON (valeur par défaut du
  CMakeLists), celui du fil numérique OFF. Le dump copie tout l'audio RX
  48 kHz vers un anneau de 1 Mo en PSRAM et l'envoie sur l'UART par un
  thread de priorité supérieure au codec, et coupe le log. Tous les
  flashs ui-refonte l'avaient. Build désormais avec
  -DC62_BASEBAND_DUMP=OFF -DC62_BASEBAND_DUMP_BURST=OFF.
- En plus : pas d'écriture flash pendant TX/RX (fcb6166f : le code
  tourne depuis cette flash, un effacement le bloque) ; redessin au
  plus à 5 Hz pendant TX/RX, touches immédiates (cee4a44d). Le dual
  watch ne bascule déjà pas en TX ni pendant un appel.
- Gain micro D-STAR +6 dB (code du fil numérique, non modifié) : ×2
  puis compression au-delà de 24000 ; pas d'effet de timing, mais un
  micro déjà fort sera compressé.
- Repris du fil numérique : 8bd45ee8 (IMBE), da09b81b (pool PSRAM
  224 Ko), 08172e34 (C4FM VW en émission), f45c0ff1 (SUIVI).
- Build C62 : FLASH 70,38 %, RAM 82,73 %, PSRAMAP 47,91 %. Avec le
  dump ON, la PSRAM débordait de 92 Ko. Tests unitaires 6/6.

**10/12 (28), ID NXDN et dPMR pris de l'identité (non flashé).**
Laurent : le 12252 était dans le Src ID du canal ; il veut l'identité.
- core (67056cb4) : la source NXDN et l'ID dPMR propre viennent
  toujours de l'identité du canal, ou de l'identité par défaut si elle
  n'en a pas, 0 si aucune n'en a. Les champs du canal restent dans la
  structure stockée mais ne sont plus lus : un 12252 resté en flash ne
  compte plus. DMR fonctionnait déjà ainsi (ID de l'identité, sinon
  l'ID radio). Test : canal 12252 + identité 12152 → 12152 émis.
- ui (15ec4f5e) : Src ID (NXDN) et Own (dPMR) retirés de l'éditeur de
  canal (la ligne Identity y est déjà). Settings > Digital > NXDN et
  dPMR : la ligne devient Identity, choisie par Haut/Bas. Cause
  probable du 12252 : un appui long sur Haut sur Src y ajoutait 100.
- Non vérifié à l'émulateur : il n'a pas NXDN ni dPMR. Tests
  unitaires 6/6, build C62 OK (FLASH 70,34 %).

**10/12 (27), retours sur le flash d1958d92 (non flashé).**
- D-STAR en entrée tardive (633a5488) : avant l'en-tête, le décodeur
  ne publie que le message des données lentes dans dv_rx. La carte en
  prenait le premier mot pour l'indicatif (« 73's ») et affichait en
  puces les RPT1/RPT2 réglés sur le poste comme s'ils étaient reçus.
  Elle montre maintenant « --- », « No callsign yet » et le message sur
  sa ligne, jusqu'à ce que l'en-tête (de l'air ou des données lentes)
  donne l'indicatif. Avant le message ou l'en-tête, dv_rx est vide et
  rien ne s'affiche : c'est le décodeur, non modifié.
- NXDN émis en 12252 au lieu de 12152 (71e301ef) : le codeur NXDN fait
  bien l'aller-retour (essai : 12152, 12252, 1, 65519 codés en SACCH
  puis décodés à l'identique, 16 bits, ni BCD ni conversion). La règle
  est : la valeur du canal ou du VFO d'abord, l'identité si elle est à
  0. Cause la plus probable : un Src ID 12252 resté sur le VFO
  (Settings > Digital > NXDN), qui passe avant l'identité. Ces champs
  affichaient la valeur brute ; ils montrent maintenant la valeur
  propre, ou « Ident. 12152 » quand c'est l'identité qui est émise.
  Taper 0 revient à l'identité. Même chose pour l'ID dPMR.
- Repris le correctif décodeur du fil numérique (c19184e9, 7f004f8d) :
  « D-STAR » dès la resynchronisation. La carte l'affiche « --- » /
  « No callsign yet » sans ligne de message, et le dernier entendu garde
  l'appelant précédent (3696c630). Séquence vérifiée à l'émulateur :
  « D-STAR », puis le message, puis « F4ABC > CQCQCQ ».
- Tests unitaires 6/6, émulateur, build C62 OK (FLASH 70,3 %).

**10/12 (26), retours après le flash 3e4688a2 (non flashé).** Laurent :
points 21 à 24, 27, 29 OK.
- VFO2 ne passait plus en mode canal (23c9834c) : Esc recharge le
  canal dont chaque côté garde l'index. Si ce canal n'existe plus
  (supprimé, ou banque choisie depuis : l'index de l'autre côté devient
  une position au-delà de la fin de la banque), rien ne se passait.
  Esc charge maintenant le canal suivant qui existe, ou le premier.
  Vérifié à l'émulateur : VFO B avec le canal 5, banque d'un seul
  canal choisie, Esc sur VFO B charge le canal de la banque. Le
  passage à CTCSS n'a pas été reproduit (MONI+1 règle le CTCSS).
- Pas du scan VFO (40d615cd) : avec None, la grille partait de la
  fréquence du VFO, donc hors grille si le VFO l'était (145,5125 en
  pas de 25 kHz). Elle est maintenant sur les multiples du pas. Une
  plage garde sa borne basse comme origine (PMR446 sur 446,00625), son
  pas propre ou celui du VFO. Une fréquence tenue ou exclue ne décale
  pas la grille (les entrées sont des indices). Le pas est respecté ;
  l'affichage peut sembler sauter car l'écran ne montre pas chaque
  sonde.
- Barre de progression plus épaisse en single watch (a0c4744b) : rail
  3 px, curseur 5 px ; dual watch inchangé.
- Dual watch : la carte d'appel prend tout l'écran, aussi en header
  compact, avec une puce « VFO A/B » ; les panneaux reviennent en fin
  d'appel (676bf4b7). Cartes des modes DMR, D-STAR, C4FM, NXDN, dPMR
  et Auto ; M17, TETRA et l'analogique gardent les deux panneaux.
- Menu principal : Spectrum et Scan avant Info et About (61d183f2).
- Tests unitaires 6/6, émulateur, build C62 OK (FLASH 70,3 %).

**10/12 (1), C4FM : indicatif sans l'en-tête (relais faible).** Laurent
reçoit bien le relais C4FM (il était juste trop faible), mais l'appelant
restait en « --- ». L'indicatif ne venait que de la trame d'en-tête ; il
est maintenant repris des trames de communication s'il manque (CSD1 de
FN 0 en V/D mode 1 et Data FR, DCH de FN 1 en DN, CRC DCH bon). Banc
V/D1 entrée tardive : « F4ABC dg7 » au lieu de « dg7 ». DN non testable
au banc (la boucle DN du banc ne décode pas, déjà avant). Build OK.

**10/12 (2), D-STAR : émission faible, indicatif en entrée tardive.**
- Émission faible (hotspot) : banc PC en boucle encodeur/décodeur, le
  vocodeur D-STAR est aussi linéaire que l'AMBE+2 (même niveau de sortie
  pour la même entrée), donc c'est le niveau micro qui manque. D-STAR
  seul : micro +6 dB, crêtes au-dessus de 24000 compressées (pas
  d'écrêtage) (`83167369`). NXDN (gelé), C4FM, DMR : niveau inchangé.
- Console : `dv tx: mic peak … rms … clipped …` chaque seconde en
  émission numérique (`407d1ed2`), pour régler le niveau sur des
  mesures (pleine échelle 32767).
- RX entrée tardive : l'en-tête répété dans les données lentes (type
  0x5n) est repris, fenêtre de 41 octets vérifiée par CRC ; indicatif,
  UR, RPT1/RPT2 (Auto) comme un en-tête reçu. Console : `dv rx: D-STAR
  header from the slow data` (`d786115e`, `ae82f03a`).
- TX : l'en-tête est aussi envoyé dans les données lentes laissées
  libres par le message (comme les ICOM), pour l'entrée tardive des
  autres stations. Voix et en-tête radio inchangés.
- Banc : entrée tardive sans message « F4ABC > CQCQCQ » en 36 trames ;
  avec message, message puis indicatif. Build OK (FLASH 65,9 %).
- À faire : publication suffixe/UR/RPT1/RPT2 au format de la carte
  appelant (thread UI).

**10/12 (3), D-STAR : champs de l'en-tête publiés.** `rtxStatus_t`
reçoit `dstar_my[9]`, `dstar_sfx[5]`, `dstar_ur[9]`, `dstar_rpt1[9]`,
`dstar_rpt2[9]` (sans espaces de fin), remplis à chaque en-tête (air ou
données lentes), vidés en fin d'appel avec `dv_rx` (qui garde
« MY > UR »). Format validé par le thread UI pour la carte appelant.
Banc : « F4ABC/ID52 », UR CQCQCQ, RPT1/RPT2 relais et DIRECT, vidés en
fin d'appel. Build OK.

**10/12 (4), D-STAR : message des données lentes publié.** Demande du
thread UI après l'appel de F5PFL/5100 (« 73's de Phil JN13RK », via
F1ZWS B/G) : `dstar_msg[21]` dans `rtxStatus_t`, sans espaces de fin,
rempli quand les 4 blocs sont reçus, vidé en fin d'appel. Banc : message
publié avec et sans entrée tardive, vidé en fin d'appel. Build OK.

**10/12 (5), D-STAR : entrée tardive visible tout de suite.** Demande du
thread UI (Laurent ne voyait rien en entrée tardive). À la resynchro, le
texte « D-STAR » est publié tant qu'il n'y a ni message ni en-tête, la
carte appelant apparaît avec la voix ; le message remplace « D-STAR »,
l'en-tête remplace le message. La resynchro après un évanouissement
(3 syncs manquées) ne vide plus l'en-tête des données lentes en cours
de collecte : vidé seulement en fin d'appel (terminateur ou délai).
Banc : « D-STAR » → message → « F4ABC > CQCQCQ ». Build OK.

**10/12 (6), C4FM VW en émission (accord de Laurent).**
- Essais OpenWebRX de Laurent, tri d'après le code de digiham/OpenWebRX :
  V1 sans son = bug d'OpenWebRX (`decodeV1VoicePayload` écrase les bits,
  `=` au lieu de `|=`) ; NXDN 12,5 = OpenWebRX démodule le NXDN à 2400
  symboles/s seulement ; VW sans son = la C62 n'émettait pas de voix VW.
- Émission VW : chaque 20 ms de micro encodé en IMBE 7200x4400
  (mbevocoder, mise en trame YSF VW), cinq blocs de 18 octets par trame,
  FN 0..6, FT 6 comme YSF2P25 vers les Yaesu ; silence codé (IMBE de
  zéros) si l'encodeur est en retard. Encodeur créé au passage en C4FM
  ou Auto, jamais au PTT (`33ae6508`, `26ea3e44`).
- Réserve PSRAM des encodeurs 120 → 224 Ko (`0f21db93`) : PSRAM 42 → 48 %,
  RAM interne inchangée (77,7 %).
- Banc PC : boucle encodeur → décodeur VW, enveloppe de la voix
  retrouvée (corrélation 0,90-0,96) ; chaîne C4FM : blocs IMBE reçus dans
  l'ordre et exacts. Build OK.
- À tester : VW vers le FT5D et OpenWebRX (OpenWebRX saute les 3
  premiers blocs de la 1re trame, sans effet).

**14/12, branche `c62_full_modes`.** Une seule branche pour tout le
travail C62 : `ui-refonte-wip-laurent-20261213` (3e1cdd6f) + le dump
baseband désactivé par défaut de `c62_tetra_f4alt_spectrum_am`
(91672a06) ; le reste de cette branche y était déjà (cherry-picks). Les
branches `c62_tetra_f4alt_spectrum` (AFC TETRA) et `test_enhance_am`
(USB/LSB, limites de fréquence) sont remplacées par des versions plus
récentes. Style Classique supprimé : l'IHM moderne est la seule
(Réglages > Affichage > Style disparaît, en-tête compact par défaut tant
que Header n'est pas choisi, bits de réglage gardés en réserve). README
réécrit pour le C62, docs mises à jour, publication de C62 Studio sur
GitHub Pages (workflow `c62-studio-pages.yml`). Pas de pré-version
publiée (Laurent, 14/12) : les vocodeurs ne peuvent pas être distribués
dans un firmware ; la CI ne fait que vérifier le build par défaut et les
README expliquent le build avec `-DC62_MBE=ON`. Build C62 complet
(`-DC62_MBE=ON`) : FLASH 77,1 %, RAM 71,3 %. Non flashé.

**14/12 soir, champs numériques (`e7ad1564`).** « P25 > Talkgroup
n'accepte qu'un chiffre » : le relâchement de la touche (événement
clavier sans touche) remettait la saisie à zéro, chaque chiffre
remplaçait donc la valeur ; touchait tous les champs (TG/NAC P25, CC et
TG DMR, RAN et IDs NXDN, DG-ID C4FM, ISSI/GSSI TETRA). Seuls Haut/Bas
démarrent maintenant un nouveau nombre. Appui long Haut/Bas : ±10 (NAC
±$10), VFO ±1 MHz, répété toutes les 250 ms tant que la touche est
tenue. Un chiffre sur une ligne numérique (éditeur de canal, Réglages >
Numérique > P25) démarre la saisie. Bornes : DG-ID 0-99 (était 127), ID
appelé NXDN 0-65535 (65535 = appel général), ID propre NXDN 0-65519, TG
P25 1-65535 aussi dans l'éditeur de canal (il était saisi comme un ID
dPMR 24 bits puis tronqué à 16 bits à l'émission). P25 TX : TG transmis
= celui du canal (trames identiques à MMDVMHost) ; 10184 vu par
OpenWebRX pour 10200 = un bit faux à la réception, à confirmer avec le
journal MMDVMHost du hotspot. Build `c62/flash_ui_20261214-2239`, non
flashé.

**15/12, analyseur de spectre : waterfall et noms des canaux.** Demande
de Laurent : un waterfall activable, spectre seul, waterfall seul ou les
deux, et le label du canal quand une fréquence affichée est celle d'un
canal mémoire. Touche 0 dans l'analyseur et Réglages > Radio > Spec.
View (Spectrum / Waterfall / Both, gardé dans 2 bits libres des réglages,
pas de changement de taille). Le waterfall garde une ligne par balayage
complet (112 lignes, 18 Ko en PSRAM sur le C62), glisse avec le centre
comme les barres et suit l'échelle 2 / 8. Depuis le VFO : nom du canal
en jaune quand le centre est la fréquence d'un canal (à 50 Hz près),
tirets cyan au-dessus du tracé sur chaque colonne qui contient un canal.
Vérifié dans l'émulateur (captures `c62/spectre_waterfall_20261215.png`,
ASAN propre en parcourant les vues, déplacements, zoom et colonnes).
Non flashé.

**15/12 matin, retours sur le waterfall et le single watch.** Laurent :
waterfall presque noir et barres minuscules en vue double. Le waterfall
ne dépend plus de l'échelle des barres : couleur selon la puissance
seule, échelle fixe -130 à -60 dBm en racine carrée des dB (bruit du
récepteur en bleu, signaux faibles en cyan). En vue double, barres sur
la moitié haute et en échelle racine carrée. Single watch : `*` échange
les deux VFO mais l'écran (fréquence / canal) restait celui de l'ancien
VFO ; l'écran et le mode de saisie suivent maintenant le VFO affiché.
Vérifié dans l'émulateur. Non flashé.

## 2026-12-16 — VFO A/B inversés après un flash, affichage du scan

VFO inversés : la sauvegarde (périodique et à l'arrêt) écrivait
`state.channel` comme VFO A et `dw_channel` comme VFO B, alors que
`state.channel` contient B quand le récepteur est sur B (dual watch,
mode Disp avec focus B, ou VFO 2 en single watch). Au démarrage la radio
repart toujours sur A : les deux VFO revenaient échangés. Correctif
`vfo_store_get()` (core/vfo_store.c), test hôte « VFO Store Test ».
Scan : Marine/PMR446/CB n'affichent plus 1x/2x mais « Scanning » et la
barre de progression.
Image flash_tp_20261216-1430, non flashée.

## 2026-12-16 — Émission D-STAR, dPMR et C4FM vers le hotspot

Retours de Laurent (MMDVM + dsd-fme) : fin D-STAR bruitée, dPMR en
« CRC ERR » puis plus de synchro, C4FM avec beaucoup de FICH/DCH en
erreur. Branche `fix/hotspot-dstar-dpmr-ysf` (worktree
`~/OpenRTX-dstar-dpmr-ysf`).

- D-STAR : notre motif de fin était bon, mais dsd-fme lit toujours 21
  trames après une synchro sans chercher la fin : en relâchant le PTT au
  milieu d'une supertrame, il décodait la fin et le silence comme des
  données lentes (« pO O … »). L'appel finit maintenant sur une
  supertrame complète (jusqu'à ~400 ms de plus après le PTT), puis la
  fin. Le motif de fin reste à ≤1 erreur pour MMDVM.
- dPMR : l'émetteur était un format maison (FS1 faux, pas de CCH, ni code
  couleur, ni embrouilleur, ni Hamming ; 1 trame vocale par 40 ms).
  Réécrit selon ETSI TS 102 658 : en-tête (préambule, FS1, HI0/HI1 en
  CRC8, code couleur), supertrames FS2/CC + CCH (CRC7, FN 0..3, ID
  appelé puis propre) + 4 trames AMBE+2, fin FS3 + END0/END1 ; IDs
  traduits par l'annexe A ; code couleur tiré de la fréquence. Modulateur
  4FSK 8 kHz de NXDN avec l'impulsion racine de cosinus surélevé 0.2 du
  § 14.2.2.2 (et non celle de NXDN). Le récepteur dPMR n'a pas changé
  (toujours l'ancien format) : à reprendre.
- C4FM : impulsion NXDN (RRC × sinc) remplacée par la RRC 0.2 de MMDVM ;
  le choix large/étroit réinitialisait le modulateur et effaçait
  l'impulsion et la pré-compensation du passe-haut 40 Hz.
- Test hôte « DV Transmit Test » (tests/unit/dv_tx.cpp) : chaîne
  d'émission → passe-haut 40 Hz → récepteurs de référence (D-STAR à la
  dsd-fme / MMDVM, dPMR à la dsd-fme / DSDcc, C4FM en RRC). Échouait
  avant chaque correctif (D-STAR fin après 18 trames au lieu de 20 ;
  C4FM œil 0,43 ; dPMR œil 0,42 avec l'impulsion NXDN), passe après.
  39/39 tests hôtes OK.
- Image flash_tp_20261216-1638_dvtx (MBE, dump OFF), non flashée. FLASH 852368 (81 %), RAM 201512 (77 %).

## 2026-12-16 — Émission bloquée (LED rouge), correction de fréquence TX

Laurent : en NXDN la radio est restée en émission, LED rouge allumée, le
PTT ne faisait plus rien, il a fallu l'éteindre. Il veut aussi corriger
la fréquence d'émission (hotspot décalé), distincte du décalage relais.
Branche `fix/nxdn-txguard-txoffset` (worktree `~/OpenRTX-txguard`), base
= image flash_tp_20261216-1657_all (8a2c1e42 + groupe par mode).

- Cause : en double veille, au relâchement du PTT la configuration repasse
  au côté réception. Si ce côté n'a pas la même vitesse NXDN (12,5 / 6,25
  kHz), dv_io remettait le moteur à zéro pendant qu'il fermait l'appel :
  la demande de fin était effacée, le moteur repartait sur un nouvel
  appel que plus rien ne terminait. Corrigé : la vitesse n'est plus
  changée pendant une émission, elle l'est au retour en réception.
- Garde-fou : 2,5 s après le relâchement sans fin d'appel, la fin est
  redemandée ; 1 s plus tard l'émetteur est coupé et la radio repasse en
  réception (message `dv tx: no end ...` sur la console).
- Test hôte « DV Transmit End Test » (tests/unit/dv_io_tx.cpp, dv_io +
  dv_link réels, audio et horloge simulés) : NXDN 12,5→6,25 et 6,25→12,5
  restaient en émission plus de 10 s avant le correctif ; flux de sortie
  bloqué coupé à 3,5 s ; D-STAR, dPMR, C4FM, P25 finissent. 41/41 OK.
- Settings > Radio > « TX Freq Corr » (es « Corr. TX ») : -1250 à +1250 Hz,
  pas de 10 Hz (100 Hz en appui long), tous les modes. Seul l'émetteur
  bouge (radio_C62.cpp) ; la réception, le contrôle de bande et les
  protocoles (code canal dPMR, clés DMR) gardent la fréquence du canal.
  Sauvegardé en fin de réglages (octet ajouté, 0 sur les anciennes
  sauvegardes). Pour un hotspot à RXOffset 75 Hz : régler +70 ou +80 Hz
  selon le sens de son erreur.
- Image flash_tp_20261216-1931_nxdnfix_all (mêmes options
  que 1657_all), non flashée. FLASH 853756 (81 %), RAM 201584 (77 %).

- Flashée le 17/12 à 09:49 (cskburn --verify-all, md5 zephyr b6c9634a…, dsp aeadbc2d… conformes).

**17/12, apps séparées (branche locale `c62-apps`).** Sonde M20 et
KISS TNC sortent du firmware et deviennent des apps compilées à part
(`apps/`, SDK `apps/sdk`, ABI `openrtx/include/apps/openrtx_app.h`).
Place : la partition DSP passe de 1 Mo à 768 Ko (image DSP
456 Ko, garde-fou au build), 8 emplacements de 32 Ko à 0x1C0000, app
exécutée depuis 128 Ko de PSRAM à 0x303A0000 (psram_ap réduit à
1664 Ko, 1053 Ko utilisés). Nouvelle app POCSAG (512/1200/2400 bauds
en parallèle, BCH 2 bits, sortie série multimon-ng), test hôte
`make -C apps test`. Installation depuis l'onglet Apps de C62 Studio
ou `scripts/c62/c62_apps.py`, sans redémarrage. Firmware compilé
(FLASH 815632 o). Pas testé sur le poste, non flashé.

**17/12 12:15, image avec les apps flashée.** Branche locale
`apps-tp-20261217` = fix/nxdn-txguard-txoffset (d0cb5d69, image flashée
le matin) + les 3 commits du système d'apps. Image
`flash_tp_20261217-1212_apps` (zephyr md5 1f863de6, DSP
inchangé aeadbc2d), flashée avec cskburn --verify-all, md5 OK. Les apps
(.capp dans le même dossier) restent à installer en liaison PC.

**20/12, lot de retours du 18-19/12 (branche locale `fixes-20261220`,
depuis `apps-tp-20261217` ce7fdfb9, l'image sur le poste).**
- DMR : « RX slot » (Both/TS1/TS2) imposait le slot reçu à tous les
  canaux. Il devient « Moni TS » On/Off : Off reçoit le TS du canal ou du
  VFO (celui de l'émission), On les deux. Les anciennes valeurs se lisent
  Off. L'émission DMR reste une porteuse continue avec le remplissage
  MMDVM dans l'autre slot (simplex/hotspot) : elle couvre l'autre TS d'un
  relais. Un vrai mode relais (salves de 30 ms calées sur le relais, sync
  MS) n'existe pas encore.
- Analyseur de spectre : les deux analyses vérifiées. Vrai :
  radio_enableRx() à chaque bin (commutateurs, filtre, 5 ms d'attente +
  5 ms de stabilisation). Faux ou marginal : la latence d'ordonnanceur
  entre deux appels (la tâche RTX rappelle spectrum_hop() aussitôt), le
  tick Zephyr (100 µs). Fait : radio_tuneRxFast() (REG_38/39 + RX enable
  seulement), enableRx complet au premier bin de chaque balayage et après
  hold/centre, RSSI lu 3 ms après le saut, 8 bins par appel. Filtre FI
  inchangé (les niveaux resteraient comparables au S-mètre).
- Dual watch : le VFO B sur un canal revient sur son canal au démarrage
  (settings.dwMem/dwMemIndex ajoutés en fin de settings).
- Saisie d'un numéro de canal : Esc ferme la bulle, sans basculer
  canal/fréquence.
- Canal mémoire : label en grand (rétréci puis défilant), fréquence en
  8 pt ; en dual watch compact, numéro + fréquence sur la ligne du haut.
- M17 : l'indicatif de l'appelant reste affiché (avant, la source LSF du
  lien remplaçait l'indicatif étendu une fois sur deux) ; « via » montre
  le lien. Mode Auto : M17 trouvé par ses syncs (démodulateur C4FM à
  8 kHz, deux syncs à 192 symboles) puis reçu par le mode M17, comme DMR.
- Tests hôte : DV Auto (M17 trouvé, DMR jamais pris pour M17), VFO store.
- 11:03, image unique avec tout : M17 remplacé par la version de la branche
  `fix/m17-auto-callsign` (d71517fd, 75b84548 : en Auto tout CAN/dst est
  entendu, PTT après un appel M17 répond en M17, l'appelant d'un appel
  relayé reste affiché), Esc en dual watch depuis l'écran canal (93f425ec),
  test DMR répéteur (da07961e). Bins
  `flash_tp_20261220-1103_all` (zephyr md5 5783dc09), pas
  flashés, remplacés par `flash_tp_20261220-1111_all_tp`, flashés le
  20/12 vers 15:47, md5 vérifié.

**20/12 16:12, spectre à trous.** Retour de Laurent sur l'image flashée : le
spectre rapide laisse des trous réguliers (124.350 MHz, 12,5 kHz, x79 : deux
bins sur quatre vides, barres et waterfall). Cause probable : après le
retune rapide, la mesure RSSI du BK4819 n'est pas toujours sortie au bout
de 3 ms et le registre lit sous le plancher. Correctif 9e8508ce : un RSSI
sous -130 dBm est relu toutes les 500 µs, 6 ms de plus au pire. Bins
`flash_tp_20261220-1612_spectrum` (zephyr md5 5a959afb), pas
flashés.

## 2026-12-20 — D-STAR, artefacts audio en fin d'émission

Laurent : en D-STAR, au relâchement du PTT, la fin de l'émission porte des
artefacts audio ; pas dans les autres modes. Cause : depuis le 16/12,
l'appel D-STAR se termine sur une supertrame complète (jusqu'à 400 ms
après le PTT), et pendant ce temps l'encodeur D-STAR continuait à coder
le micro (clic du PTT, bruits de manipulation) : c'était envoyé comme de
la voix. Les autres modes (YSF, NXDN, DMR, P25) n'encodent plus rien une
fois la fin demandée. Correctif : `dstar_prime_one()` s'arrête aussi à
la fin ; les trames déjà en file partent, puis la trame de silence
D-STAR standard (9E 8D 32 88 26 1A 3F 61 E8). Test hôte « D-STAR Tail
Test » (tests/unit/dstar_tail.cpp, codec qui marque chaque trame du
numéro de la trame micro) : avant, des trames micro d'après le
relâchement passaient à l'antenne ; après, aucune. Branche
`fix/dstar-tail-20261220` (worktree `~/OpenRTX-dstar-tail`, partie de
fixes-20261220 bd1371d1).

## 2026-12-20 soir — Fin D-STAR/C4FM sur OpenWebRX, niveau micro numérique

Laurent (image 1850) : sur OpenWebRX, erreurs et artefacts audio après
chaque émission D-STAR et C4FM, « le poste continue d'émettre un truc » ;
en numérique, la voix émise paraît faible.

- D-STAR : digiham (le décodeur D-STAR d'OpenWebRX) ne cherche le motif
  de fin qu'à l'endroit des données lentes d'une trame (72 bits après le
  début de la tranche suivante). Notre motif unique, juste après la
  dernière trame, tombe avant : digiham continuait à jouer le bruit
  comme de la voix jusqu'à quatre supertrames (> 1 s) après la fin. Le
  modem MMDVM envoie le motif trois fois ; on fait pareil. Test « D-STAR
  Tail Test » : modèle de digiham, 43 trames de bruit jouées avant,
  aucune après (seule la tranche du motif, 20 ms).
- C4FM : digiham rejoue les trames suivantes comme voix tant qu'il n'a
  pas décodé une trame de fin (TC), jusqu'à 12 trames. Deux trames TC au
  lieu d'une (robustesse, cause non prouvée sur PC : notre TC se décode
  bien au banc).
- Niveau micro : les encodeurs prenaient le micro brut (D-STAR seul
  +6 dB). Nouveau `core/mic_agc.c` dans dv_io pour tous les modes
  numériques (D-STAR, C4FM, NXDN, dPMR, DMR, P25 ; pas M17) : crêtes de
  parole vers −3 dBFS, baisse immédiate, hausse 10 dB/s pendant la
  parole, −12 à +24 dB, maintien pendant les pauses, limiteur doux
  au-dessus de 24000. Gain D-STAR propre ramené à 0 dB. La ligne console
  `dv tx: mic peak …` donne aussi le gain. Test « Mic AGC Test ».
- Branche `fix/dv-tail-level-20261220` (worktree `~/OpenRTX-dv-tail2`,
  partie de combined-20261220 e7f2eab2). 45/45 tests hôtes.

**20/12 (soir), C4FM : V/D1 muet sur OpenWebRX, mode Data, bruit en DN.**
Laurent (image 2103) : D-STAR bon, C4FM coupe bien à la fin, volume bon ;
V/D1 sans audio sur OpenWebRX, mode Data inutile, DN avec un bruit de
fond (« comme un parasite ») et une voix chevrotante, pas en VW.

- DN : la table de blanchiment PN9 d'un bloc DN (`ysf_pn95`, ysf.c)
  finissait par 1 1 1 1 1 0 0 0 au lieu de 1 1 1 1 0 0 0 1 (dsd-fme,
  MMDVMHost 0xF1, le générateur lui-même). Le bit 100 porte le bit 46
  des 49 paramètres (bit bas de b7, un coefficient spectral) : il
  partait inversé dans chaque bloc DN depuis le 7/12. De C62 à C62 la
  même table servait des deux côtés, d'où rien vu au banc. Corrigé
  (e6477913). La réception DN d'un Yaesu en profite aussi.
- Silence DN : n'appelle plus l'encodeur (zéros encodés depuis le côté
  émission pendant que le fil encodeur tournait) ; trame de silence
  AMBE+2 fixe (937891d6).
- V/D1 : nos trames sont justes, OpenWebRX ne peut pas en jouer.
  digiham (0.6, jketterl et luarvique) écrit `out[k / 4] = …` au lieu
  de `|=` dans `decodeV1VoicePayload` : seuls 2 bits par octet restent,
  aucune trame V/D1 ne se décode, quel que soit l'émetteur (Yaesu
  compris). Le V/D1 marchait vers le FT5D (8/12). Pas de contournement
  possible côté émission.
- Banc PC `scripts/c62/ysf_audio_test.sh` (tests/unit/ysf_audio.cpp,
  vrai vocodeur) : parole → dv_link au rythme radio → récepteur RRC →
  lecture des blocs comme digiham. Avant : DN 0/400 blocs justes (bit
  46 dans les 400) ; après : V/D1 400/400, DN 400/400, VW 399/400. Test
  « YSF Frame Test » : bloc DN relu par la méthode digiham.
- Mode Data FR retiré du choix (menu rapide, éditeur, saisie, C62
  Studio) : V/D1 → DN → VW. Un canal qui garde Data est affiché et émis
  en DN, l'octet n'est pas réécrit (codeplugs intacts).
- Branche `fix/c4fm-vd1-dn-20261220` (worktree `~/OpenRTX-c4fm`, depuis
  l'image 2103, 10f3d499). 45/45 tests hôtes, test_core.js OK. Image
  `flash_tp_20261220-2144_c4fm`, non flashée.
## 2026-12-20 nuit — Sensibilité micro (Settings > Radio > Mic Gain)

Demande : un réglage de gain micro à l'émission ; le niveau actuel
convient, la valeur par défaut doit le garder tel quel.

- Échelle : −6 à +6 dB par pas de 1 dB, défaut 0 dB (affiché « 0 dB »,
  « +3 dB »…), comme « TX Freq Corr » (Haut/Bas ou molette, maintien =
  répétition). Champ `settings_t.micGain` ajouté en fin de structure
  (queue C62, 20/32 octets) : les sauvegardes existantes lisent 0 =
  comportement d'avant, une valeur hors plage compte pour 0 dB.
- FM : le gain multiplie le micro (48 kHz) avant le BK4819, dans
  csk6_codec.c, avec saturation à pleine échelle.
- M17 : le gain multiplie le micro après le ×13 existant, avant Codec2
  (audio_codec.c), avec saturation.
- D-STAR, C4FM, NXDN, dPMR, DMR, P25 : un gain avant l'AGC serait annulé
  par elle ; le gain déplace la cible de l'AGC (−3 dBFS à 0 dB, −9 dBFS à
  −6 dB). Au-dessus de 0 dB les crêtes entrent dans le limiteur doux :
  plus fort, plus compressé, jamais écrêté.
- À 0 dB rien ne change, bit à bit (test « Mic Gain Test » : identité,
  saturation sans repliement, AGC identique à 0 dB, −6 dB = 6 dB plus
  bas). Branche `feat/micgain-20261220` (worktree `~/OpenRTX-micgain`,
  partie de all-20261220-spectrum 8da790a3).

## 2026-12-21 — Mic Gain FM et Mic Gain Dig

Laurent (image 2149_allfix) : Mic Gain sans effet en C4FM, seulement en
FM ; demande un deuxième réglage pour le numérique.

- Cause, mesurée au banc PC avec le vrai vocodeur AMBE+2 (parole réelle,
  micro à −20 dBFS crête) : le réglage déplaçait la cible de l'AGC. Avec
  un micro calme l'AGC est déjà près de son plafond (+24 dB) et le
  limiteur doux plie les crêtes : +3/+6 dB ne donnaient que +0,8/+1,2 dB
  de niveau décodé (−6 dB donnait bien −3,6 dB). De plus un récepteur
  qui a son propre gain automatique sur la voix décodée (le C62 lui-même
  dans mbe_codec.c, sans doute aussi les décodeurs logiciels) rattrape
  tout écart : −24,5 dBFS quel que soit le réglage.
- Nouveau : deux réglages dans Settings > Radio. « Mic Gain FM »
  (l'ancien champ micGain, −6..+6 dB, FM seule) et « Mic Gain Dig »
  (micGainDig ajouté en fin, −12..+12 dB, tous les modes numériques,
  M17 compris). En numérique le gain s'applique APRÈS l'AGC (cible
  inchangée), puis un limiteur doux (genou 24000, jamais d'écrêtage) ;
  en M17 après le ×13, avant Codec2. 0 dB = bit à bit comme avant.
- Mesure (niveau décodé sans AGC de réception, par rapport à 0 dB) :
  −12 dB → −12,0 ; −6 → −4,7 ; +3 → +2,4 ; +6 → +5,0 ; +9 → +7,5 ;
  +12 → +9,3 dB.
- Les commits Mic Gain avaient converti CMakeLists.txt, threads.c et les
  tables de chaînes en fins de ligne LF : remis en CRLF.
- Branche `feat/micgain-dig-20261221` (worktree `~/OpenRTX-micdig`),
  partie de combined-all-20261220b 56fa8266 (image 2149_allfix, avec les
  correctifs C4FM).

## Spectre : barre de squelch (21/12)

Demande de Laurent : une barre horizontale en pointillés, réglable ; tout
pic qui la dépasse arrête le balayage et on écoute (dans le bon mode)
jusqu'à la fin de la communication, puis le balayage reprend.

- Touches dans le spectre : `*` court = régler la barre (Haut/Bas ou
  1/3 ±1 dB, 2/8 ±5 dB, `#` la retire, `*`/OK/Esc terminé, fermeture
  seule après 6 s) ; `*` long = barre affichée ou non. Niveau gardé dans
  les réglages (settings.specSql, octet ajouté en fin, défaut −100 dBm).
- Barre orange en pointillés sur l'échelle des barres (vue spectre et
  vue mixte) ; pendant le réglage, tirets plus longs + niveau en dBm. En
  bas : « x79 S-85 » ; « SQL » (ou « SQL AM », « SQL DMR »…) pendant un
  arrêt sur la barre, « HOLD » pour `#`.
- Arrêt : la colonne en magenta, sa fréquence (ou le nom du canal) en
  haut en magenta. Fin de com = niveau 3 dB sous la barre pendant 2 s.
  Une colonne pas revue dans les 600 ms après l'accord = faux pic, le
  balayage repart tout de suite. `#` pendant l'arrêt = on repart et
  cette colonne est ignorée jusqu'à ce qu'elle repasse sous la barre
  (utile pour une porteuse continue, un canal de contrôle).
  OK pendant l'arrêt = le VFO (ou le canal) passe sur ce qui est entendu.
- Mode d'écoute : FM, AM, USB, LSB tels quels ; spectre VFO numérique =
  le mode du VFO (ses réglages) ; spectre des canaux mémoire = mode de
  chaque canal, le numérique D-STAR/NXDN/C4FM/DMR/M17 via le moniteur
  Auto (pas de filtre RAN/CC/TG) ; dPMR, P25 dans leur mode ; TETRA en FM
  (comme avant).
- Le scan et le roaming, qui utilisent aussi le balayage, n'ont jamais
  la barre (chaque départ l'efface).
- Tests PC : spectrum_test (nouveaux cas squelch), 47/47 tests meson OK,
  émulateur C62 (c62/spectre_squelch_20261221.png).
- Branche `feat/spectrum-sql-20261221` (worktree `~/OpenRTX-specsql`),
  partie de f604f05f (image 1327_tpchan).

**21/12 (soir), largeur d'émission D-STAR / DMR, DMR muet sur OpenWebRX.**
Laurent (image 1739_merged) : D-STAR et DMR sembleraient déborder de leur
bande ; son D-STAR moins bon que NXDN / P25 ; DMR non décodé par
OpenWebRX ; V/D1 C4FM toujours muet.

- Banc PC : `dv_link` avec le vrai vocodeur, interpolateur 48 kHz, FM,
  passe-haut 40 Hz, puis la vraie chaîne d'OpenWebRX (image Docker
  slechev/openwebrxplus-softmbe : digiham 0.6.11, csdr 0.18.40).
- Largeur calculée (99 % de la puissance) : D-STAR 5,0 kHz (±1200 Hz),
  NXDN 6,25 4,1 kHz, DMR 7,5 kHz (4FSK idéal : 7,6), P25 8,0, C4FM 9,6.
  Rien ne déborde dans les échantillons, le DMR n'est pas écrêté. Ces
  valeurs supposent l'étalonnage 23000 = 2400 Hz (mot 0x582) ; la
  déviation réelle à l'antenne n'a jamais été mesurée.
- DMR muet, vraie cause : digiham ne connaît que les syncs BS et MS. La
  C62 émettait les syncs direct-mode TS1 / TS2 depuis le 8/12 (14) : 0 s
  d'audio au banc. Correctif : syncs MS sur TS2 (le défaut ; MMDVM_HS les
  accepte, l'AnyTone les affiche TS2), 8,9 s d'audio sur 9. TS1 garde ses
  syncs direct-mode (seules à dire TS1) : toujours muet sur OpenWebRX.
- D-STAR : 0,1 % de bits faux en sortie du démodulateur d'OpenWebRX. Les
  trames D-STAR reçues par cette chaîne, décodées par mbevocoder,
  donnent PESQ 2,2 à 2,8 (DMR : 2,4 à 2,9) ; par le décodeur logiciel de
  l'image (mbelib-neo 2.0.0), 1,3 à 1,6 (DMR : 1,7 à 2,1). La perte vient
  donc surtout de ce décodeur, pas de l'émission. D-STAR non modifié.
- V/D1 : confirmé, muet dans la vraie chaîne ; les mêmes dibits relus
  avec `|=` redonnent la voix. Correctif d'une ligne à appliquer côté
  OpenWebRX : `scripts/c62/openwebrx/digiham-ysf-vd1.patch`.
- Test « DV Transmit Test » : syncs émises sur TS1, TS2 et canal jamais
  réglé. 47/47 tests hôtes.

**21/12 (nuit), DMR TS1 sur OpenWebRX et fin d'appel C4FM.**
Laurent (image 2150_dmrsync, flashée) : D-STAR mieux, DMR bon en TS2 mais
pas en TS1, V/D1 OK, artefacts en fin de transmission en C4FM seulement.

- C4FM : la voix s'arrêtait net sur la trame de fin (au banc, dernier
  échantillon décodé jusqu'à ±15000), alors que D-STAR, DMR et P25
  finissent leur supertrame en silence. Une trame de silence (100 ms) est
  émise avant les deux trames de fin : la voix décodée retombe à zéro.
  Cause plausible, à confirmer à l'écoute.
- DMR TS1 : digiham ne connaît pas les syncs direct-mode. En TS1, une sync
  voix sur quatre est une sync de relais (BS), avec un en-tête et une fin
  de plus, les numéros de slot devant les salves et des salves « idle »
  sur TS2. Aucune sync MS ni TS2 : un hotspot simplex ignore toujours le
  TS1. TS2 : échantillons identiques à 2150_dmrsync.
- Banc : OpenWebRX joue tout l'appel TS1 ; la C62 le reçoit complet
  (132 salves sur 132, slot 1). Pas vérifié : comment une autre radio
  (AnyTone) prend ce mélange de syncs en TS1.
- 47/47 tests hôtes.

**22/12, fin d'appel C4FM : la vraie cause, vue à l'antenne.**
Laurent (image 2246_ts1_c4fmfin) : DMR TS1 et TS2 bons, artefacts de fin en
C4FM inchangés. Enregistrement IQ de la C62 sur 145,525 MHz (RTL-SDR,
`~/c62/iq_c4fm_20261222/a.cu8`) : trois appels DN, un NXDN. OpenWebRX (au
banc) joue jusqu'à une seconde de bruit après la fin des appels DN.

- Les trois appels DN sont coupés en pleine trame, sans la trame de silence
  ni les deux trames de fin. Seul un changement de mode coupe ainsi
  l'émetteur : au relâchement du PTT, la double veille (focus sur l'autre
  côté) et le mode Auto envoient aussitôt la configuration de réception, et
  `rtx_task` l'appliquait pendant la fin d'appel. Elle attend maintenant la
  fin de l'émission (`dv_io_ending`), pour tous les modes de dv_io.
- Un appel DN et l'appel NXDN ont un trou de 150 ms (porteuse sans
  modulation) juste avant la fin : le récepteur perd le calage des trames.
  Cause la plus probable : l'écriture des réglages en flash, retenue par le
  PTT seulement et faite dès le relâchement. `nvm_poll` attend maintenant
  que l'émetteur soit éteint (`rtx_transmitting`), M17 et FM compris.
- La trame de silence ajoutée le 21/12 reste (sans effet audible).
- Déduit du code et du signal, à confirmer par un nouvel enregistrement.
- 47/47 tests hôtes (« DV Transmit End Test » complété).
- Confirmé le 22/12 à 11 h 20 avec l'image `flash_tp_20261222-1032_c4fmcut`,
  double veille active (enregistrement `b_calls.cu8`) : les quatre appels DN
  finissent par leurs deux trames de fin, plus aucun trou, en DN comme en
  NXDN. Laurent n'entend plus d'artefact sur OpenWebRX.

## 2026-12-22 — Tous les correctifs sur la base

Les correctifs du 16 au 22/12 n'étaient que dans l'image combinée. Ils sont
maintenant sur la base (branche `base-20261222`, partie de `c62_full_modes`
da07961e), et les versions qui ajoutent un mode partent d'elle.

- Repris un par un depuis `combined-20261220` 38159d5d : écart de code vérifié
  contre cette branche, il ne reste que ce qui n'appartient pas à la base.
- Label de canal et Moni TS : la version flashée remplace celle de la base
  (ba2ee841). Moni TS vaut 3 (On) ; toute autre valeur se lit Off.
- Groupe par mode : DMR, P25 et dPMR gardent chacun le leur dans le canal
  (`core/chan_dst.c`). CHIRP et Studio font le même échange au changement de
  mode : avant, le groupe DMR devenait le groupe P25.
- CHIRP et Studio : Moni TS corrigé (Studio écrivait 1, que la radio lit
  Off), ajout de TX Freq Corr, Mic Gain FM, Mic Gain Dig et de la barre de
  squelch du spectre. CHIRP n'offre plus Data FR en C4FM.
- Éditeur de canal : la sélection reste sur « Mode » quand le mode change et
  que la liste des lignes change avec lui.

## 2026-12-22 — 512 canaux mémoire

Laurent : 64 canaux, c'est trop peu. La base passe à 512 canaux (branche
`feat/c62-channels-512`).

- Zone de canaux à la fin de la partition (0x78000, 160 Kio) : 20 groupes de
  26 canaux, deux pages de 4 Kio par groupe (`OCH1`, séquence et CRC). Une
  modification réécrit seulement l'autre page de son groupe, une seconde
  après, jamais en émission ni en réception. Cache des 512 canaux en PSRAM
  (78 Ko).
- Migration au premier démarrage : les 64 canaux de l'image et leurs
  identités sont copiés dans la zone, groupe 0 en dernier (une coupure
  pendant la copie la refait au démarrage suivant). L'image v8 n'est pas
  modifiée : un ancien firmware démarre encore avec ses 64 canaux.
- La base de contacts passe de 560 à 400 Kio : 9 308 contacts (9 751 sans
  index). Laurent en a 3 895.
- Banques et Skip sur les 512 canaux : les 128 premiers là où l'ancien
  firmware les lit, les suivants à la fin de la zone des listes de scan
  (1 216 octets au lieu de 688).
- Menus : index de liste sur 16 bits (liste des canaux, banques, choix des
  canaux d'une banque), saisie au clavier jusqu'à 512.
- Lien PC : le hello donne la zone de canaux (octets 21 à 28). CHIRP, C62
  Studio et `c62_chirp.py` lisent et écrivent la zone (ou les 64 canaux d'un
  ancien vidage) et recopient les canaux 1 à 64 dans l'image. CHIRP montre
  les emplacements 1 à 512.
- Tests : zone de canaux (migration, coupure pendant une écriture, page
  abîmée), banques à 512, CHIRP et Studio (canal 300 et 512, hello).

## 2026-12-22 — C62 Studio : déplacer un canal

Demande de Laurent (branche `feat/studio-chan-move`) : ne plus cliquer cent
fois sur Monter ou Descendre.

- Le numéro d'un canal se tape dans la colonne # ; « + Nouveau au n°… » crée
  un canal au numéro choisi ; glisser-déposer par la poignée ⠿.
- Numéro pris : rien n'est écrasé. Les canaux gênants se décalent d'un numéro
  jusqu'au premier emplacement libre. Au clavier, Studio demande d'abord et
  propose aussi l'échange.
- Identité, Skip, banques et canaux des VFO A et B suivent (sauf les VFO quand
  une banque est active : la radio enregistre alors un rang, pas un numéro).
- Le tableau reste sur le canal déplacé, créé ou dupliqué.

## 2026-12-22 — Accents dans les labels

Laurent : un label saisi dans Studio avec un accent est coupé à l'accent, la
suite n'apparaît qu'une fois la partie gauche défilée.

- Cause : les polices s'arrêtent à l'ASCII. Une lettre accentuée avait une
  largeur nulle, et `_ui_truncateToWidth` y voyait la fin de la place.
- L'affichage dessine la lettre de base (é → e), en Latin-1 (noms écrits par
  Studio et CHIRP) comme en UTF-8. Le nom enregistré garde son accent.
- Un caractère sans dessin ne coupe plus le texte.
- Studio : un caractère hors Latin-1 (œ, apostrophe courbe, accent décomposé)
  devient lisible au lieu d'un octet au hasard.
- Tests : `gfx_text.cpp`, `test_core.js` ; avant/après dans l'émulateur.

## 2026-12-22 — DMR : l'appelant affiché suit le changement de TS

Laurent : Moni TS off, deux canaux du même hotspot, un par TS, les deux TS
occupés. En changeant de canal, la voix est la bonne, mais l'écran garde
l'identifiant de l'autre TS.

- Cause : le récepteur n'annonce un appel qu'à son début ou quand il change.
  À fréquence égale, il continue sans repartir de zéro : le filtre de TS
  changeait pour la voix, mais l'appel déjà affiché restait et celui de
  l'autre TS, écarté à son début, n'était jamais repris.
- `DmrStatus` garde maintenant l'appel de chaque TS, filtré ou non, et
  `dmrStatus_refilter()` applique les nouveaux filtres aux appels en cours
  (TS, CC, TG, Moni). Sans Moni TG, la voix de l'autre TS restait muette
  jusqu'à l'appel suivant : corrigé aussi.
- Un appel tout juste terminé ne reste plus affiché 3 s sur un canal qui ne
  le prend pas, ni après un changement de fréquence.
- Tests : `dmr_filter.cpp` (échoue sans la correction). À valider sur le
  poste.

## 2026-12-23 — Rebase sur c62/tetra de sp5wwp (0fbbe83e)

Branche `c62_full_modes-rebase-20261223` : les 67 commits d'amont du 02/12 au
05/12, nos commits par-dessus.

- Repris : correctif TETRA DMO, messages SMS M17 (menu Messages), décodage
  M17 souple, Codec2-mod, filtre du micro du codec, squelch en S-mètre.
- Émission : l'interface ferme maintenant `pttDisable` ; `txDisable` est le
  verrou dur (canal ou mode en réception seule). DMR, P25, D-STAR, NXDN,
  dPMR et C4FM lisent `pttDisable`.
- Squelch : niveaux 0 à 11 (S0 à S9+20 dB) au lieu de 0 à 15, pour le FM,
  le scan et le mode Auto. Le seuil d'un même chiffre change : à revérifier.
- Gardé de notre côté : minuterie du clavier éclairé, réveil de l'écran sur
  voix TETRA claire seulement (un message texte réveille aussi).
- Les commits intermédiaires ne compilent pas forcément : l'adaptation est
  dans le dernier commit de code.
- Tests PC : 59/59. À valider sur le poste.

## 2026-12-23 — Auto : P25 cherché sur le flux 48 kHz

Retour de Laurent après le flash de la 1648 : P25 toujours pas détecté en
Auto. Le correctif du 22/12 y était bien.

- Reproduit sur PC avec un signal P25 passé par le bruit, le filtre FI et le
  discriminateur : l'Auto ratait P25 sous environ 17 dB de rapport
  signal/bruit, à partir d'environ 1 kHz d'écart de fréquence, et toujours en
  simulcast (LSM). Le mode P25 recevait tous ces signaux.
- L'Auto cherchait P25 dans un échantillon sur six, sans filtre. Il lit
  maintenant le discriminateur à 48 kHz et y cherche P25 avec le démodulateur
  du mode P25 (C4FM et LSM). Les autres modes reçoivent toujours un
  échantillon sur six.
- Double veille : le côté est gardé tant que l'Auto a passé la main au
  récepteur P25.
- Console en Auto : `dv auto: P25 NAC … level … DC …` à la détection ; chaque
  seconde où l'Auto joue de la FM, `dv auto: P25 syncs N, NID ok N, …`.
- Lequel de ces défauts jouait à l'antenne n'est pas établi. À valider sur le
  poste, charge CPU de l'Auto comprise.

## 2026-12-24 — Puissance sur le poste et FM en 6,25 kHz

Laurent : choisir sur le poste les niveaux de puissance de Studio (0,5 W
compris), et avoir la largeur 6,25 kHz sur le poste, dans CHIRP et Studio.

- Puissance : touche 6 du menu rapide 0,5 / 1 / 2,5 / 5 W ; 6 maintenue,
  niveau suivant parmi tous (0,5 à 3,5 W par 0,5 W, puis 5 W). Éditeur de
  canal : tous ces niveaux.
- 4 et 4,5 W ne sont pas proposés : la commande de l'ampli est limitée à 60 %,
  atteints à 3,9 W, la sortie est donc celle de 5 W. Les watts sont des
  réglages, jamais mesurés.
- Au-delà de 6,5 W (possible dans Studio), le calcul débordait et la puissance
  retombait : borné à 5 W, Studio aussi.
- FM 6,25 kHz (valeur 2, les canaux existants ne changent pas) : filtre RX
  2,0 kHz (1,7 en signal faible), excursion TX divisée par deux par rapport au
  12,5 et au 25 kHz, qui ont la même. Largeur à l'antenne non mesurée.
- Le mode 6,25 kHz propre à la puce n'est pas utilisé : il saturait le
  discriminateur sur ce poste.
- Un émetteur FM applique maintenant la largeur de son canal même si l'autre
  côté de la double veille écoutait avec une autre.
- CSV : colonne Bandwidth (6.25), avec le mode NFM. CHIRP : case « FM 6.25
  kHz » dans les propriétés OpenRTX, niveaux de 0,5 à 5 W, et une puissance
  intermédiaire n'est plus arrondie quand on modifie autre chose.
- Un ancien firmware prend un canal 6,25 kHz pour du 25 kHz.
- Tests PC : 61/61, CHIRP et Studio, menus dans l'émulateur. À valider sur le
  poste.

## 2026-12-24 (soir) — BF en 6,25 kHz, scan et spectre

Laurent (image 1514_power_bw625) : BF très basse en 6,25 kHz même à fond ;
la barre du scan fait des allers-retours et des émissions ne sont pas
trouvées ; dans le spectre, une fréquence change de niveau quand elle
devient la fréquence centrale.

- 6,25 kHz : l'excursion est divisée une seule fois (REG_40 0x4d2 -> 0x269,
  voix, CTCSS et 1750 Hz ensemble), donc 6 dB de BF en moins chez tout
  récepteur qui ne compense pas. Le C62 ne compensait pas : +6 dB après le
  démodulateur (REG_43 bit 2), en 6,25 kHz seulement. Émission inchangée.
- Fréquences manquées (depuis le 20/12, 984279fb) : le premier canal de
  chaque lot de 16 était lu 5 ms après un redémarrage du récepteur, quand le
  RSSI remonte encore de -160 dBm. Sur le journal du poste du 20/12
  (`flash_tp_20261220-1949_specdiag3`) : 2 à 19 dB sous les autres colonnes.
  Avec 16 canaux ou moins, toujours le même canal. Le balayage ne redémarre
  plus le récepteur, et attend le RSSI quand il le faut.
- À côté d'un signal fort, le niveau bougeait de moins de 1 dB entre deux
  lectures et passait pour stable : 3 ms d'accord demandés, sauf entre deux
  colonnes calmes.
- Écoute du centre (#) : la barre montrait le RSSI d'avant le balayage puis
  le redémarrage ; elle part maintenant du niveau reçu. La traînée des
  barres suit le centre.
- Barre du scan : elle suivait la sonde, en avance sur la décision, et
  revenait sur le candidat (jusqu'à 15 entrées) ; 16 canaux faisaient 13
  tours par seconde. Elle suit les entrées décidées, un tour par seconde au
  plus, et se pose sur le canal tenu.
- Canaux mémoire sondés en 12,5 kHz quand le canal de départ est en 6,25.
- Un VFO sans plage balayait les multiples de son pas : changé juste après,
  section suivante.
- À vérifier sur le poste : tout. Le bit 2 du REG_43 vient du firmware
  UV-K1/K5, jamais mesuré sur le C62.

## 2026-12-24 (soir) — Scan VFO : la grille part du VFO

Laurent : sur 446 MHz les canaux sont décalés, le scan doit partir de la
fréquence exacte.

- Avec None, la grille était arrondie aux multiples du pas (40d615cd, 10/12).
  En 12,5 kHz, un VFO sur 446,00625 sondait 446,000, 446,0125... : aucun des
  16 canaux PMR446. Elle est maintenant VFO ± n x pas, et le reste au retour
  en début de bande, à la reprise et sur ▲▼. Remplace le choix du 10/12 : un
  VFO hors grille balaie donc hors grille.
- Les plages partaient déjà de leur borne basse exacte, avec leur pas ou
  celui du VFO. La plage PMR446 couvre les 16 canaux dans les images d'avant.
- Barre, exclusion (#) et reprise comptent en entrées : elles suivent.
- RX étendu, pas de 6,25 kHz ou moins : la liste (65535 entrées) se
  remplissait vers le bas et rien au-dessus du VFO n'était balayé. Elle garde
  maintenant les entrées les plus proches des deux côtés.
- Une borne tapée au clavier a 4 décimales : 446,00625 se tape 446,0062, soit
  50 Hz d'écart, sans effet. La plage PMR446 fournie est exacte.
- Calcul dans `scan_range_list` (`scan_ranges.c`), testé sur le PC. À
  vérifier sur le poste.

## 2026-12-25 — BF en 6,25 kHz, suite

Laurent (image 2126_scan_vfo) : spectre et scan bons ; en 6,25 kHz l'audio
reste bien plus faible qu'en 12,5 ou 25. Sens pas précisé : les deux traités.

- Émission : rien n'avait changé. L'excursion est la moitié (REG_40 0x269, un
  choix de moitié, sans source ni mesure). Chaîne FM simulée sur 9 voix : 6,2
  à 6,5 dB de moins qu'en 12,5. Le filtre TX à 2,5 kHz n'en fait que 0,2 à 0,5.
- Un niveleur (`core/fm_narrow.c`) remonte les passages faibles vers les
  crêtes avant la puce : +4,8 dB en moyenne simulée (3,0 à 6,4 selon la voix),
  crête d'excursion jamais plus haute (-0,1 à -1,2 dB), largeur à 99 %
  inchangée. Retard 7 ms. Pauses pas remontées.
- L'ALC de la puce (REG_4B, actif) vient après et n'est pas simulé : il peut
  réduire ce gain.
- Réception : le +6 dB de la puce (REG_43 bit 2) était bien écrit et rien ne
  l'annulait, mais son effet n'a jamais été mesuré ici. Remplacé par +7 dB sur
  les échantillons, juste avant le haut-parleur, crêtes pliées et pas
  écrêtées. Le filtre RF de 2,0 kHz ne coûte que 0,3 dB.
- CTCSS et 1750 Hz : faits par la puce, inchangés. 12,5, 25 et numérique :
  échantillons et registres inchangés.
- Excursion plus forte (à décider, pas fait) : x1,2 = +1,6 dB, x1,4 = +2,9 dB,
  x1,6 = +4,1 dB, pour 1,2 / 2,3 / 3,4 dB de plus dans le canal voisin.
- À vérifier sur le poste.

## 2026-12-26 — Pas aéronautique de 8,33 kHz

Demandé par Laurent. Un pas de plus dans la liste (réglage Step), entre 6,25
et 10 kHz : VFO, analyseur de spectre, scan VFO et pas des plages de scan.

- Le pas exact est 25/3 kHz. Il s'écrit 8333 dans la liste, mais les calculs
  (`core/freq_step.h`) comptent 25000/3 Hz : trois pas font 25 kHz, et
  118 -> 137 MHz -> 118 retombe juste. Un pas de 8333 Hz dériverait de 1 Hz
  tous les trois pas.
- En 8,33, Haut/Bas va toujours sur un canal aéronautique : depuis 118,0125,
  le pas suivant est 118,01667. Une fréquence à moins de 1 kHz d'un canal
  compte comme ce canal. L'écart TX/RX est gardé.
- Le VFO affiche 118,00833 et 118,01667 (deux derniers chiffres en petit).
- La plage de scan « Air » reste à 25 kHz : mettre son pas à 8,33 dans
  Menu > Scan > Ranges pour balayer tous les canaux.
- Les noms de canaux aéronautiques (118.005 pour 118.000 en 8,33) ne sont pas
  affichés : l'écran montre la fréquence réelle.
- Le filtre AM n'est pas changé.
- Testé sur le PC (calculs, listes de scan, colonnes du spectre). À vérifier
  sur le poste.

## 2026-12-26 — Double veille : menu ouvert pendant un appel

Laurent : en double veille, un appel reçu sur le VFO A se coupait quand il
ouvrait un menu, et le poste passait sur B.

- Un menu ouvert pendant un appel garde maintenant le côté reçu jusqu'à la
  fin de l'appel et du temps de maintien.
- Ouvrir ou fermer un menu ne change plus que le verrou d'émission
  (`rtx_setTxGate()`) : avant, le récepteur était reconfiguré et pouvait
  perdre l'appel.
- Le balayage du spectre, du scan et du roaming met le récepteur en FM : le
  mode du canal revient toujours à la fin, même si seul le verrou d'émission
  a changé entre-temps.
- Test PC « Dual Watch Menu Test ». Validé par Laurent sur le poste.

## 2026-12-27 — P25 à 48 kHz en Auto sur la base

- Laurent a donné son accord pour porter sur la base la recherche de P25 à
  48 kHz (section du 23/12).
- Il valide aussi le pas de 8,33 kHz, les accents, l'affichage de l'appel DMR
  et le retour du mode du canal après un balayage (26/12).

## 2026-12-27 — Entête, raccourcis, 32 banques et canaux Roaming

- Entête : DW en double veille *Recv*, R en inversé, M en mono.
- Settings > Radio : Reverse et Mono, temporaires (tout changement de canal
  ou de fréquence les annule).
- Raccourcis : appui long sur 1 à 9 sauf 5, à choisir dans les réglages ;
  rien par défaut.
- 32 banques au lieu de 10. Un ancien firmware relit les 10 premières tant
  que les suivantes sont vides.
- Canal TETRA de type Roaming : il suit une banque et garde son nom, son
  filtre et sa puissance. Le scan mémoire et le spectre l'ignorent.
- GSSI saisi directement dans le canal TETRA, sans créer de liste.
- Studio, module CHIRP et CSV à jour (colonnes Roaming et Gssi).
- Testé sur le PC (tests, émulateur). À vérifier sur le poste.

## 2026-12-29 — Une banque par VFO, listes rapides, lampe

Demandes de Laurent :

- Haut ou bas maintenu défile dans toutes les listes : 15 lignes à la fois
  pour les canaux, les contacts et les canaux à cocher d'une banque ; ligne
  par ligne, vite, dans les autres (banques, plages, identités, réglages...).
- Chaque VFO a sa banque. La choisir dans le menu ne change que le VFO actif ;
  les deux sont gardées à l'extinction (`settings.dwMem`, bits 1 à 6 pour B).
- Banque affichée avec le canal : son nom en bas à droite du panneau en
  double veille (`Bk3`, la troisième, s'il manque de place), `Bk3` à côté du
  numéro sur l'écran simple.
- Raccourci *Flashlight* : la lampe à côté du bouton de volume.
- Au passage : au démarrage, un canal choisi dans une banque était relu par
  son rang et non par son numéro ; charger un canal depuis la liste avec une
  banque active prenait aussi le rang.

## 2026-12-29 — DCS en FM, réception et émission

Demande de Laurent : le DCS manquait. Choisir d'abord le mode, puis la valeur
de la tonalité, en RX et en TX.

- Éditeur de canal et Settings > FM : *RX Tone* et *TX Tone* (Off, CTCSS,
  DCS N, DCS I), puis *RX Value* et *TX Value*. RX et TX sont indépendants.
- 104 codes standard, de 023 à 754, polarité normale (N) ou inversée (I).
- Menu rapide, touche 1 : après les trois positions CTCSS viennent les trois
  positions DCS ; 2 et 3 changent la valeur.
- Le format des canaux ne change pas : le DCS est dans trois octets libres
  des canaux FM. Un ancien firmware lit ces canaux sans tonalité.
- Studio, module CHIRP et CSV à jour (colonnes DtcsCode, DtcsPolarity,
  RxDtcsCode, CrossMode, comme CHIRP).
- Trouvé au passage : le mot CTCSS envoyé à la puce débordait à partir de
  107,2 Hz, en RX et en TX. Corrigé.
- Testé sur le PC (tests, émulateur). À vérifier sur le poste avec une radio
  DCS : décodage, émission, polarité et excursion.

## 2026-12-30 — Close Call

Demande de Laurent : trouver un émetteur proche sans connaître sa fréquence.
Captures classées par puissance, écoute en Auto, une touche pour en chercher
une autre, une pour rester sur la fréquence, une pour l'ajouter aux canaux sur
le premier emplacement libre, sans le valider.

- Menu > Close Call, ou raccourci *Close Call*. `#` une autre, OK garde la
  fréquence dans le VFO, `*` ouvre la liste des canaux, 0 change de bande.
- Deux recherches en alternance : le compteur de fréquence du BK4819 (0,2 s,
  le plus fort seulement) et un balayage du niveau au pas de 20 kHz. Le
  compteur n'a pas de puissance : le niveau est mesuré ensuite sur la
  fréquence trouvée, et c'est lui qui classe et qui écarte les faux résultats.
- Les fonctions du compteur dans le pilote étaient inutilisées et fausses
  (fin de mesure jamais vue, fréquence mal calculée). Corrigées.
- Code : `core/close_call.c`, test « Close Call Test ».
- Testé sur le PC (tests, émulateur). À vérifier sur le poste : le compteur
  n'a jamais tourné sur un C62 ; portée, seuil de 20 dB et durée d'un tour.

## 2026-12-30 — Validé par Laurent, porté sur la base

- Validé sur le poste : DCS et CTCSS, canaux Roaming, Reverse et Mono, lampe,
  banque par VFO et défilement des listes. Close Call aussi, en attendant ses
  essais en extérieur : sensibilité inchangée d'ici là.
- À la demande de Laurent (« ajoute tout »), la base prend aussi la double
  veille rapide et la correction des trames DMR entendues en FM, décrites
  ci-dessous. Lui ne les a pas encore confirmées sur le poste.

## 2026-12-30 — Double veille : signal cherché sur chaque côté

- En *Recv*, un côté sans signal est quitté tout de suite, au lieu d'être
  gardé tout le *DW Hold*. Le niveau brut est lu dès l'arrivée : deux mesures
  à plus de 6 dB du bruit du côté (et du squelch en analogique) font un
  signal, une seule est un parasite. Les mesures couvrent une trame DMR
  (70 ms) ou TETRA (120 ms).
- Avec un signal : squelch en analogique, synchro en numérique, puis le temps
  de nommer l'appel (DMR et TETRA 1,5 s, P25 2,5 s, autres 0,6 s). *DW Hold*
  reste le temps gardé après un appel, et l'attente maximale de la synchro.
- Bruit appris par côté : il baisse tout de suite, monte d'1 dB par passage
  vide, jamais au-dessus de -110 dBm.
- Trames DMR entendues une demi-seconde en FM (FM + DMR, 737 kHz d'écart) :
  après une bascule, le filtre du RSSI gardait une partie du niveau de
  l'autre canal et pouvait ouvrir le squelch FM. Il repart de zéro à chaque
  canal. Cause probable, pas prouvée : l'autre piste est un DMR très fort qui
  gêne le récepteur sur le canal FM.
- Code : `core/dw_dwell.c`, `rtx_freshRssi()`. Tests « Dual Watch ». Temps
  calculés, jamais mesurés sur le poste.

## 2026-12-30 au 2027-01-02 — Émission numérique, DMR relais, batterie

Tout est dans l'image qu'utilise Laurent depuis le 02/01 ; envoyé sur la base ce jour-là.

- **Entête** : DW en petite icône, valeur S coupée à +20 pour tenir.
- **D-STAR** : indicatif d'un appel pris en cours, voté sur plusieurs trames.
- **TETRA** : cellule sur les panneaux de double veille ; appels des autres
  timeslots en petit sous la ligne du groupe, sans les jouer.
- **C4FM** : réception au-dessus de la priorité de l'UI, vocodeur sans
  `cosf()` par échantillon ; réception calée sur chaque synchro ; émission
  avec blocs voix en avance, symbole extérieur à 2700 Hz. Validé RX et TX.
- **P25 et NXDN 12,5** : symbole extérieur à 1800 et 2400 Hz ; P25 envoie
  toute la voix codée avant le relâché du PTT. P25 validé avec le hotspot.
- **DMR émission** : trames voix en avance ; réveil d'un relais ou d'un
  hotspot duplex (CSBK BS_Dwn_Act), sinon trois bips et « No repeater » ;
  émission calée sur la voie descendante (*Rpt timing*, 50 ms par défaut,
  40 à 60 ms OK) ; *TS gate* : PA coupé hors du slot du poste (vers 40 ms ;
  Off donne le meilleur BER) ; sortie PA (REG_36) remise à chaque émission.
- **DMR réception** : l'appel entendu garde haut-parleur et écran pendant
  *Reply hold* (5 s), le PTT répond à son TS et son TG s'il est de la liste
  du canal ; *Other TS* affiche l'autre timeslot (TG et indicatif ou ID),
  même Moni TS sur Off ; un changement de canal efface l'appel gardé et le
  TS du canal passe en premier quand les deux sont occupés ; **#** bascule
  l'écoute sur l'autre TS (le PTT répond alors au TS et TG choisis).
- **Réglages** : un canal mémoire modifié en cours d'usage (mode, TG, UR...)
  ne s'enregistre plus, seul l'éditeur le fait ; module M17 par # sur un
  canal mémoire ; réglages sauvés une fois stables.
- **Micro et audio** : *Mic Noise Red* (bruit entre les mots, modes
  numériques) ; niveau M17 égalisé aux deux bouts.
- **Batterie** : courbe Li-ion, tenue pendant l'émission, charge terminée
  distinguée, LED de charge jamais laissée allumée, entrée de charge dans
  Info. Validé par Laurent (01/01).
- **PTT** : un canal en réception seule ne laisse plus le PTT mort après
  un scan ou une banque roaming.
