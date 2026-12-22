---
name: c62-ui
description: Work on the C62 user interface of OpenRTX (branch c62_full_modes): compact header, mode colours, dual watch panels, caller card, contacts database, identities, spectrum analyser, emulator captures. Use before any UI change on the C62.
---

# C62 user interface

Load `c62-workflow` too. Branch `c62_full_modes` (it merges the former
`ui-refonte` work).

## State

| Step | Feature | State |
|---|---|---|
| 1 | Spectrum: P1/P2 short/long jump, `#` columns 19/39/79/159 | Built, flashed 9 Dec (0235b6b0) |
| 2 | Compact header (Settings > Display > Header) | Flashed |
| 3 | Dual watch: orange PTT side, green RX side, A/B square | Flashed |
| 4 | Caller card + "last heard" line | Flashed, not tested on the air |
| 5 | Contacts database (13,032 + 96 edits journal) | Flashed; database not imported on the radio |
| 6 | Named identities (8) | Flashed |
| 7 | Modern style (`ui_theme.c`); Classic removed 14 Dec | Flashed |
| 15-16 | Spectrum keys reworked (df99ed93), memory spectrum | 7cb024f7 flashed 11 Dec, validated |
| 16-24 | Scan (VFO ranges, banks, Skip scan, Menu > Scan), list navigation, CH n entry | 7cb024f7 flashed 11 Dec, validated |
| 32 | Apps: Sonde M20, KISS TNC; M17 identity; screen buffer in PSRAM | Built (8722d232), not flashed |
| 33 | Dual Watch OFF / Disp / Recv; Power line in channel editor | Built (f456c487), not flashed |
| 34 | Long `*` = lock, long `#` = scan, MONI + 0 = copy VFO | Built (c677368c), not flashed |
| 43 | Quick menu value bubble (1 s), NXDN 2/3 TG-/+, arrows RAN-/+ (963961bb) | Validated 13 Dec |
| 43 | PC link screen shown by the host's wake burst; KISS key 4 = baud | Flashed 13 Dec (caacd30d) |
| 45 | Label large, spectrum squelch bar, TX Freq Corr, Mic Gain FM/Dig, Moni TS, talkgroup per mode, loadable apps | Flashed 20-22 Dec (combined image) |
| 44 | Spectrum waterfall (key 0, Settings > Radio > Spec. View), channel names and ticks on the VFO analyser | Built 15 Dec, not flashed |

9 Dec, Laurent: "tout semble fonctionner". 11 Dec: corrections of
7cb024f7 validated. Current key map: `docs/c62-user-guide.md` section 1.

## Files

- `openrtx/src/ui/default/ui.c` (key handling, menus), `ui_main.c`
  (main screens, header, caller card), `ui_menu.c` (menus, channel editor,
  Digital pages), `ui_contacts.c`, `ui_identities.c`, `ui_theme.c` (all
  colours, one table).
- `openrtx/src/core/contacts.c`; `scripts/c62_contacts.py` (+
  `test_c62_contacts.py`); `scripts/c62_chirp.py` (`Identity` column,
  images v4-v8).
- Storage: settings v8 with a fixed 32-byte tail at the end of the image
  (add new settings there, no new version); identities at 0x2BC000 (two
  4 KiB pages with CRC); contacts journal 0x2C0000 (2 x 8 KiB), image
  0x2C4000 (560 KiB).

## Test procedure

1. Emulator first: `meson compile -C build_linux openrtx_linux_c62` and
   run it; commands `call DMR F4ALT > TG208` / `call off`, `hold KEY [ms]`.
   Emulator files in `$XDG_STATE_HOME/OpenRTX/` (`contacts.bin`,
   `contacts_journal.bin`, `identities.bin`).
2. Screenshots before/after into `captures/<feature>/`, with a
   `comparaison.png` / `planche.png` board for Laurent.
3. Compare emulator captures before and after: only the screen touched
   may change.
4. Unit tests: `meson test -C build_linux` (`Contacts Test`, `Identity
   Test`), `python3 scripts/test_c62_contacts.py`, `test_c62_chirp.py`.
5. On the radio: the screens touched, in each mode and in dual watch.

## Pitfalls

- UI work must not change decoders or `dv_link.c` (caller card reads
  existing state only), unless Laurent asks for it.
- Notices: `_ui_mainNotice` (1.5 s, main screens) and `_ui_quickNotice`
  (1 s, drawn over the quick menu); one bubble buffer, 27 characters.
- The cable's host TX line is the PTT pad: PTT counts after 30 ms low
  without an edge (`platform.c`), so serial bytes never key TX.
- RAM is tight (~82 %): the 96-edit overlay costs 2 points. Measure.
- `c62_chirp.py import` without `--from` erases contacts and identities.
- No xmodem on the C62: imports go through cskburn.
- Text entry: cursor after the last character; P2 deletes one character.
- Keep `docs/c62-user-guide.md` sections 1-10 in step with any key or
  menu change (keys, quick menu, menus, spectrum, scan, apps).
- Key conflicts: check the key in every state (main screen, scan, TX,
  locked, M17 edit). Example: `#` held in TX must only send the 1750 Hz
  tone, not start a scan or copy a VFO.
- No flash writes while TX/RX (code runs from that flash); redraw at most
  5 Hz during TX/RX.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. Add one State row per new
UI step; when Laurent validates a screen on the radio, write
"Validated <date>" in its row. Record new key bindings in the user guide.
