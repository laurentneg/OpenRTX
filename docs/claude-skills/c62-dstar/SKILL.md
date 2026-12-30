---
name: c62-dstar
description: Work on D-STAR on the Retevis C62 OpenRTX firmware: GMSK modem, header, RPT1/RPT2 with MMDVM hotspots, slow data, end of call, AMBE encoder speed. Use before any D-STAR change or report.
---

# D-STAR on the C62

Load `c62-workflow` too. Reference: MMDVM hotspot, dsd-fme.

## State

| Date | Part | State |
|---|---|---|
| 8 Dec 2026 (7) | TX and RX with the hotspot | **Validated by Laurent** |
| 20 Dec 2026 | End of TX (f74a6afe, 959d1f18) | No microphone after PTT release, end pattern three times; good per Laurent |
| 30 Dec 2026 | Callsign of a call joined late | Slow data header voted bit by bit over the superframes; bench only, on-air test pending |

## Files

- `dv_link.c`: GMSK demodulator (bit-centre interpolation, interpolated
  zero crossings, slow offset tracking), data sync resync ±2 bits every
  21 frames, late entry on exact sync, end pattern (55 55 55 55 c8 7a, ≤ 4
  errors), slow data (LSB first, descrambled 70 4f 93, 4 blocks of 6),
  `ds_gmsk_tx` with a precomputed integer pulse table, `dstar_fix_module`.
- Encoder: AMBE 3600x2400, created on mode entry, never during TX;
  `MBEVOCODER_DSTAR_WEIGHTED_QUANTIZER=0` for speed.
- TX half-buffers of 20 ms (960 samples at 48 kHz).

## Test procedure

1. C62 → hotspot: header accepted by MMDVMHost (no "non repeater RF header"
   / "wrong repeater"), voice on the reflector, `dv tx: silence 0`.
2. Hotspot → C62: full call without cut, no noise at the end; console
   `D-STAR end of call after N frames`, no `sync missed`.
3. dsd-fme on the C62 TX must read `+DSTAR` (same sense as the hotspot).

## Pitfalls

- RPT1/RPT2 module in the **8th** position (`F4XXX  B` / `F4XXX  G`);
  flag1 0x40 when RPT1 is neither empty nor DIRECT.
- RPT fields are 8 chars: copy text padded with spaces, reload 8 chars
  (an old bug read 10 and overflowed into RPT2).
- Do not invert the TX polarity: the original sense was right.
- Decode AMBE one frame per pass, or bits fall behind and 256 are dropped.
- A missing 20 ms input half-buffer = a whole 96-bit frame missing: an
  exact sync on an unexpected frame re-aligns the superframe counter.

## History

- 8 Dec (rounds 1-7): demodulator rewritten, resync, late entry, slow
  data, real voice TX, header flags, module position, end of call.
  Validated.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
