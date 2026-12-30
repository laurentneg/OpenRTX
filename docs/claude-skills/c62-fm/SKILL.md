---
name: c62-fm
description: Work on analog FM on the Retevis C62 OpenRTX firmware (wide/narrow, CTCSS, repeater offset, tone burst 1750 Hz, squelch). Use before any FM change or FM bug report.
---

# C62 FM

Load `c62-workflow` too.

## State

| Date | Commit | State |
|---|---|---|
| before Dec 2026 | upstream | RX/TX OK |
| 8 Dec 2026 | | Tone burst (PTT + MONI) present, frequency setting OK |
| 9 Dec 2026 | | Opening a real repeater with the tone burst: **to test** |
| 24 Dec 2026 | feat/power-bw625 | FM 6.25 kHz, power 0.5 to 5 W on the radio: bench only, **to test on the air** |
| 29 Dec 2026 | c62_full_modes | DCS RX/TX added, CTCSS word fixed from 107.2 Hz up. **Validated by Laurent on the radio 30 Dec** (codes, polarity and deviation not detailed) |

## Files

- `platform/drivers/baseband/radio_C62.cpp`, `BK4819.c`: FM RX/TX, gains,
  AFC (REG_73 bit 4 is turned on by FM and inherited by the digital modes:
  suspect if a digital mode drifts after FM).
- Tone burst: `ui.c` (PTT + MONI sets `state.tone_enabled`), BK4819 tone
  generator 1 (REG_70 gain 66, REG_71 = f x 10.32444), mic muted, carrier
  kept (REG_30 changed without reset).
- Setting *Radio > Tone Burst* (1750, 2100, 1000, 1450 Hz) stored in the
  4 free bits of the `kbd_timer` settings byte (0 = 1750 Hz).

- 6.25 kHz (`BW_6_25` = 2, last value: never renumber): REG_43 filter
  2.0 / 1.7 kHz in the 12.5 kHz mode, REG_40 0x269 (half of 0x4d2), in
  `bk4819_SetFilterBandwidth()`, called for RX and TX. The voice level is
  made up on the 48 kHz samples (`core/fm_narrow.c`, called by
  `csk6_codec.c`): RX +7 dB, TX a leveller that never raises the peaks.
  REG_43 bit 2 (+6 dB) is not used: never measured. The chip's 6.25 kHz
  mode (<5:4> = 1) is avoided: discriminator at the rails on this radio.
- Power: `c62_apcDuty()` (`c62_tx_power.h`), quadratic, never measured.

- CTCSS/DCS: `core/fm_tone.c` (kind and value of each side, stored bytes
  89 to 93 of the channel: always go through its functions). DCS is
  decoded and sent by the BK4819 (`bk4819_enable_cdcss()`); the TX gain is
  the UV-K5 firmware's, the deviation was never measured here.

## Test procedure

1. RX/TX with a reference radio, wide and narrow, with and without CTCSS.
2. Tone burst: open a real repeater; check the tone frequency with a
   second receiver or SDR and the deviation level.
3. 6.25 kHz: width on an SDR against 12.5 kHz, voice both ways, CTCSS, then
   back to 12.5 / 25 kHz and to a digital mode.
4. After FM, switch to NXDN/C4FM/DMR and check RX still works (AFC).

## Pitfalls

- The FM AGC table and REG_49 are saved by `bk4819_set_am()` and restored
  when leaving AM/SSB: a new mode must not break that save/restore.
- The settings image layout must not move: use free bits or the 32-byte
  tail.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
