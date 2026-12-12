---
name: c62-nxdn
description: Work on NXDN 6.25 kHz (NXDN48) and 12.5 kHz (NXDN96 EHR) on the Retevis C62 OpenRTX firmware: modem, dv_link pull_nxdn, AMBE+2 vocoder speed, TX level. Both are frozen; use this before any NXDN change or report.
---

# C62 NXDN (6.25 and 12.5 kHz)

Load `c62-workflow` too. Reference radio: AnyTone 890.

## State

| Date | Commit | Part | State |
|---|---|---|---|
| 8 Dec 2026 | `8d0a484b` | NXDN 6.25 RX and TX | **Validated / frozen** |
| 8 Dec 2026 | `2d6c1781` | NXDN 12.5 RX and TX | **Validated / frozen** |
| — | — | NXDN 12.5 in Auto | Not included; Laurent to decide |

## Frozen scope

- RX 6.25: `openrtx/src/protocols/NXDN/nxdn_modem.c` (8 kHz demodulator,
  `ONSET_GUARD = 96`), `pull_nxdn()` and the onset re-arm in
  `openrtx/src/rtx/dv_link.c` (300 ms = 720 symbols), AMBE+2 decoder in
  `mbe_codec.c`, speaker output.
- TX 6.25: `DV_MIC_DIV = 1` (no mic division, +12 dB), encoder thread,
  4 slots per superframe.
- 12.5: C4FM modem (RRC 0.2, 4800 sym/s), ±2400 Hz outer symbol,
  deviation word 0x1633, `pull_nxdn()` reused on the 4800 dibits.
  TX: preamble, 2 VCALL frames, then voice frame / VCALL frame
  alternately, then TX_REL.
- Vocoder speed patches in `platform/targets/c62/CMakeLists.txt`
  (`autocorr()` 64-bit fast path, imbe_vocoder unity build, float
  synthesis in `mbe_render_voiced_interpolated()`). They serve every AMBE
  mode: do not remove.
- Channel byte: bit 6 of `nxdn_96` = 12.5 kHz (also used by DMR flags).

## Test procedure

1. Three or more calls in a row from the AnyTone without touching the C62:
   every call heard (onset re-arm).
2. C62 TX, voice loud, normal and whispered: `dv tx: silence 0`,
   `thread` well under 20 ms; AnyTone volume at mid-course.
3. RX loud voice: `decode max` under 20 ms, `speaker gaps` ~0.
4. Repeat for 12.5 (quick menu MONI+4, display `NXDN 12.5`).
5. PC bench: `nxdn_burst001.wav` (reference capture) through the real
   modem; 8-9 frames decoded on all 6 decimation phases (dsd-fme: 8).

## Pitfalls

- Reverse 40 Hz high-pass on RX: removed (amplified pre-call noise 32x).
- Cut-outs only on loud/voiced speech = vocoder too slow, not the modem.
- dsd-fme: NXDN is `-fi`; `-fs` (DMR) shows nothing.
- AnyTone NXDN 9600 is "Group Call 9600bps/EHR", normal polarity: same
  vocoder as 6.25. An "inverted" mode is not needed (RX detects polarity).

## History

- 7-8 Dec: HPF inverse removed, ONSET_GUARD 96, onset re-arm after each
  call, encoder and decoder made fast enough, mic +12 dB. 6.25 validated.
- 8 Dec: 12.5 kHz added and validated.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
