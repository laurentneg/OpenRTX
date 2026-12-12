---
name: c62-ssb
description: Work on USB/LSB receive on the Retevis C62 OpenRTX firmware (BK4819 SSB path, AGC, AF gain). SSB is frozen; use this before any USB/LSB change.
---

# C62 USB / LSB receive

Load `c62-workflow` too.

## State

| Date | Commit | State |
|---|---|---|
| 8 Dec 2026 | round 2 | USB and LSB OK. **Validated / frozen** |

## Frozen scope

- `bk4819_set_ssb_agc()` in `BK4819.c`: calls `bk4819_set_am_agc()`
  (AM AGC table and 50/32 thresholds) without changing it.
- `radio_C62.cpp`: USB/LSB use `bk4819_set_ssb_agc()`; REG_48 AF gain 1
  at -6 dB (`C62_SSB_REG48_GAIN1`) saved on entry, restored on exit.
- Audio path: BASEBAND2, IF 0, LO offset -3 kHz and 3 kHz mix for LSB,
  AFC off (same as the UV-K5 reference).

## Test procedure

1. Squelch 0 or low. USB on a known station (144.300 MHz, beacon), weak
   then strong: voice understandable.
2. LSB on an LSB signal: voice not inverted.
3. FM → AM → USB → LSB → FM: each mode receives; AM unchanged.

## Pitfalls

- Fixed manual gain (index 6, -58 dB) received nothing: keep the AGC.
- FM AGC thresholds (84/56) saturate the codec ADC: the C62 audio goes
  through the CSK6 ADC, unlike the UV-K5. Use the AM thresholds.
- If saturation returns: `C62_SSB_REG48_GAIN1` 0x0800 (-12 dB) or 0x0C00
  (-18 dB). If muffled above 1.5 kHz: widen REG_43 for SSB only (0x3448).
- An AM change changes SSB (shared AGC function).

## History

- 8 Dec round 1: FM AGC table, everything saturated.
- 8 Dec round 2: AM AGC table, AF -6 dB. Validated and frozen.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
