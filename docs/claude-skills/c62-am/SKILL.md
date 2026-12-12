---
name: c62-am
description: Work on AM (airband) receive on the Retevis C62 OpenRTX firmware: BK4819 AM AGC, the AM audio low-pass, strong/weak signal tests. AM is frozen; use this before any AM change or AM bug report.
---

# C62 AM receive

Load `c62-workflow` too.

## State

| Date | Commit | State |
|---|---|---|
| 8 Dec 2026 | `e8b81498` | Strong and weak signals OK. **Validated / frozen** |
| 9 Dec 2026 | ui-refonte | Laurent reports muffled ("étouffé") sound. **Open**, not reopened yet: ask before touching |

## Frozen scope

- `platform/drivers/baseband/BK4819.c`: `bk4819_set_am()`,
  `bk4819_set_am_agc()` (chip AGC on, index 3, table
  0x03BE/0x037B/0x027B/0x007A, REG_14 = 0, REG_49 = 50/32, REG_49 saved and
  restored when leaving AM).
- `platform/drivers/audio/csk6_codec.c`: AM low-pass `am_lowpass`
  (Butterworth 4th order, 2.8 kHz, `am_lp_coef`).
- AM branch of `radio_enableRx()` in `platform/drivers/baseband/radio_C62.cpp`.
- `bk4819_set_am_agc()` is also called by SSB: an AM change changes SSB.

## Test procedure

1. Strong signal (nearby TX or generator at -30 dBm and above): no
   saturation, stable volume.
2. Weak airband: little hiss, voice not muffled.
3. AM → FM → AM: FM gains restored.
4. USB/LSB unchanged; spectrum and dual watch unchanged.

## Pitfalls

- The old software gain ladder driven by RSSI oscillated (RSSI falls when
  gain falls). Keep the chip AGC.
- Muffled audio report: the first knobs are the low-pass cutoff (2.8 kHz;
  raising it to 3.2-3.5 kHz trades hiss for clarity) and the RF filter
  (REG_43). Both also affect what was validated: propose, do not apply,
  until Laurent reopens AM.

## History

- 7 Dec: saturation and hiss fixed (chip AGC from the UV-K5 custom
  firmware, 4th-order low-pass instead of 1st order at 3 kHz).
- 8 Dec: validated and frozen.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
