---
name: c62-workflow
description: Build, flash, test and log any change to the OpenRTX firmware for the Retevis C62. Load it before touching C62 code, and together with the mode skill (c62-fm, c62-am, c62-ssb, c62-nxdn, c62-c4fm, c62-dstar, c62-dmr, c62-auto, c62-tetra-m17, c62-ui).
---

# C62 firmware workflow

Common rules for every C62 mode. Each mode skill adds its own files,
frozen parts, tests and pitfalls.

## Modes without a skill yet

dPMR is built (`-DC62_MBE=ON`) but never tested on the air. When work on
it starts, create `c62-dpmr` from the same layout (State, Files, Test
procedure, Pitfalls, History, Updating this skill).

## Ground rules

- Talk to Laurent in French. Code, comments, commit messages and English
  docs stay in English.
- **Frozen means frozen.** A part marked *Validated / frozen* in a mode
  skill or in `SUIVI.md` is not modified without an explicit request from
  Laurent in the current conversation. A bug report about it counts as a
  request only for that bug: fix the smallest thing, say what was touched.
- Never modify the M17 and TETRA paths (see `c62-tetra-m17`).
- Check that a change in shared code (`dv_link.c`, `mbe_codec.c`,
  `radio_C62.cpp`, `BK4819.c`, `csk6_codec.c`, `ui*.c`) does not alter a
  frozen mode. Re-run that mode's PC bench when one exists, and say so.
- Keep the storage layout compatible: settings live at `0x2B0000` in two
  copies; new settings go in the fixed 32-byte tail; never write
  `0x3B0000` / `0x3C0000` (per-radio calibration).

## Build

The exact command depends on the worktree and is kept at the top of
`SUIVI.md` of the branch you build. Read it there; do not guess. Known form
(run from `~`, the Docker image `openrtx-c62` is built from
`scripts/c62/Dockerfile`):

```bash
sudo docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/work \
    openrtx-c62 c62-build -DC62_MBE=ON -DC62_BASEBAND_DUMP=OFF
```

- `-DC62_MBE=ON` enables every digital voice mode (D-STAR, NXDN, dPMR,
  C4FM, DMR, Auto). Without it those modes are not compiled.
- `-DC62_BASEBAND_DUMP=OFF` for normal use: the dump mutes the console.
- CMake remembers options in `build_c62`: pass an option again with its
  default value, or delete `build_c62`, to drop it.
- Report FLASH and RAM percentages after each build. Watch RAM (about
  82 % in December 2026).
- Linux emulator for UI work: `meson compile -C build_linux
  openrtx_linux_c62` (see `c62-ui`).

## Flash

Radio in burn mode: radio off, hold the lower side key, power on, release
(screen stays dark). Do not press the main PTT while flashing. `cskburn`
resets the radio after each command: enter burn mode before every command.

```bash
sudo cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v --verify-all \
    0x100000 <tree>/build_c62/zephyr/dsp_firmware.bin \
    0x000000 <tree>/build_c62/zephyr/zephyr.bin
```

- Full backup before a risky flash (storage layout change, first flash):
  `--read 0x0:0x400000:backup.bin`, read twice, compare sha256. A full
  4 MiB read at 115200 baud takes several minutes: tell Laurent before.
- Keep a copy of each flashed image with its commit id.

## Test loop

1. PC bench first when the mode has one (scratchpad programs that compile
   the real `dv_link.c`, modem and vocoder code on the host with a WAV or a
   synthetic signal). Give before/after figures.
2. Build, give Laurent the exact flash command and a short French test
   list: what to do on the air, what to expect, which console lines to
   copy (`picocom -b 115200 /dev/ttyUSB0`).
3. Read his report, fix, repeat. One change set per round, numbered in
   `SUIVI.md` as `**date (n), title.**`.

Console lines: `dv tx: superframes, silence, thread ms` (encoder late if
`silence > 0` or `thread` above the frame time), `dv rx: decode max,
speaker gaps, input late` (decoder late if `decode max` > 20 ms).

Capturing what the radio receives: build with `-DC62_BASEBAND_DUMP=ON`,
put the radio in **M17 mode** (flat path), `python3
scripts/c62_bbdump.py -p /dev/ttyUSB0 -t 200 -o name`. About 9x slower
than real time: do not stop it early. Decode with `dsd-fme` using the
right option (`-fi` NXDN, `-fy` C4FM, `-fs` DMR, `-fz` M17, `-xr` for
inverted polarity). A wrong option looks like "no sync".

## Updating the skills (mandatory)

After every fix that Laurent tests on the air, before ending the turn:

1. Update the mode skill: the **State** table (date, commit, result), add
   the cause and the fix in one or two lines under **History**, add any new
   trap under **Pitfalls**, and adjust **Test procedure** if the test
   changed.
2. When Laurent says a part works ("validé", "ça marche", "parfait"),
   mark it *Validated / frozen* with date and commit, and list the files and
   functions it covers.
3. When a frozen part is reopened at his request, write who asked, when,
   and why, then re-freeze after his new validation.
4. A lesson that applies to several modes (timing, vocoder speed, polarity,
   storage) goes here in **Shared lessons**, not copied into every skill.
5. Keep `SUIVI.md` (French log) and `docs/c62-user-guide.md` (English user
   guide) in step: a user-visible change also updates the guide.
6. Keep skills short: facts that save the next session time. Move old
   history lines to `SUIVI.md` when a section passes ~40 lines.

## Shared lessons

- Always build with `-DC62_BASEBAND_DUMP=OFF -DC62_BASEBAND_DUMP_BURST=OFF`
  unless capturing: the dump defaults to ON, steals CPU from the codec
  (D-STAR cut-outs on every ui-refonte flash until 10 Dec) and mutes the
  log. Check `build_c62/CMakeCache.txt` when a new build tree is used.

- The CSK6 codec decimates 48 kHz to 8 kHz by 6; digital demodulators run
  at 8 kHz. Benches must decimate the same way and test all 6 phases.
- The Cortex-M33 has no double-precision FPU: any `double` in a per-sample
  loop (vocoder synthesis, filters) makes the decoder late. Profile on the
  PC with gprof, check the ARM object for `__aeabi_d*` calls.
- Encoder or decoder late shows up as audio cut-outs that depend on the
  voice (loud/voiced slower than whispered). Look at `dv tx` / `dv rx`
  timings before suspecting the modem.
- An inverse 40 Hz high-pass on RX amplifies the noise before a call:
  removed in NXDN and C4FM. Do not reintroduce it.
- Onset/reacquire logic must be re-armed after each call (300 ms without
  a good frame), or the second call is lost.
- BK4819 deviation words above about 0x800 are not linear: prefer scaling
  samples, keep the word near the validated values.
- Repeat a polarity hypothesis with a reference decoder (dsd-fme) on the
  radio's own TX before flipping signs.
- Windows commits: check that new files are added and that line endings
  stay LF (`core.autocrlf input`).
