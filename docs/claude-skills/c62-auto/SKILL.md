---
name: c62-auto
description: Work on the Auto mode (receive-only multi-mode detection D-STAR, NXDN 6.25, C4FM, DMR, FM, then PTT in the detected mode) on the Retevis C62 OpenRTX firmware. Auto is frozen; use this before any Auto change.
---

# Auto mode on the C62

Load `c62-workflow` too.

## State

| Date | Commit | State |
|---|---|---|
| 8 Dec 2026 (13) | `2d6c1781` | **Validated / frozen** |
| 9 Dec 2026 (1) | af45f0e3 | Unfrozen at Laurent's request for: FM opens after 500 ms without digital sync, last mode remembered, detected settings kept, PTT in the detected mode, save to channel. Flashed. Re-freeze after his tests |
| 20 Dec 2026 | 05f9ee61 | M17 found and handed to the M17 receiver; reported silent on the air: **open** |
| 23 Dec 2026 | see git log | P25 looked for at 48 kHz with the P25 mode's demodulator, C4FM and LSM: **to be tested on the air** |
| — | — | NXDN 12.5, dPMR not in Auto (Laurent to decide for NXDN 12.5) |

## Files

- `dv_link.c` Auto path, option `CONFIG_DVAUTO` (on when D-STAR, NXDN,
  C4FM and DMR are built).
- Discriminator read at 48 kHz (`dv_io.c`, `wide_rx`): P25 is looked for in
  all of it (`dv_link_auto_p25`), the others get one sample in six.
- Flat 8 kHz path; receivers called in turn on the same samples, each one's
  code unchanged. First confirmed call wins until 300 ms after its end.
- Confirmation: NXDN and C4FM on a valid frame; D-STAR on header, or late
  entry plus the next sync; DMR on an LC. Voice decoded before
  confirmation is not played.
- FM: RSSI above squelch for 500 ms without any digital sync; 300 Hz
  high-pass (order 4), 750 µs de-emphasis, 2.8 kHz low-pass, `AUTO_FM_GAIN`.
- Console: `dv auto: locked on N` (0 D-STAR, 1 NXDN, 3 C4FM, 4 DMR),
  `dv auto: end of N`, `dv auto: FM peak in … out …`.

## Test procedure

1. Calls in each mode on one frequency: correct lock, no FM blip before
   a digital call, late entry works.
2. 2 minutes of noise and 20 s of FM voice: no false digital lock.
3. PTT after a call: TX in that mode with the detected settings; with
   nothing detected: beep, no TX.
4. Watch CPU: four demodulators at once.
5. Bench (scratchpad auto/ab.c): D-STAR 141/141, NXDN 144/144, DMR 144/144.

## Pitfalls

- Late-entry D-STAR alone locked on noise about once in 2 minutes.
- RAN, DG-ID and DMR slot filters are ignored on purpose (Auto takes all).
- Any change in a mode receiver changes Auto: re-run the Auto bench.

## History

- 8 Dec: created and validated. 9 Dec: extended at Laurent's request.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
