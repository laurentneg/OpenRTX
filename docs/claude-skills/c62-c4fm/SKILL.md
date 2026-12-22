---
name: c62-c4fm
description: Work on C4FM / Yaesu System Fusion (YSF) on the Retevis C62 OpenRTX firmware: ysf_modem, FICH, V/D1, DN, VW, DG-ID, deviation words, repeater RX. Use before any C4FM change or report.
---

# C4FM (YSF) on the C62

Load `c62-workflow` too. Reference radio: Yaesu FT5D.

## State

| Date | Part | State |
|---|---|---|
| 8 Dec 2026 | Simplex RX: V/D1, DN, VW (narrow) | Working, validated by Laurent |
| 8 Dec 2026 | Simplex TX: V/D1 narrow and wide, DN | Working (DN fixed by FEC-only ambe49) |
| 10 Dec 2026 | Repeater RX | Works when strong enough; callsign also read from communication frames |
| 10 Dec 2026 | VW TX (IMBE, 08172e34) | Built, to test |
| 20 Dec 2026 | DN whitening table (a0531267) | Two wrong bits fixed; V/D1 silent on OpenWebRX is digiham's bug (patch in `scripts/c62/openwebrx`) |
| 22 Dec 2026 | End of call (1c7f15ff) | **Confirmed on the air** by Laurent |
| — | FT5D VW wide → C62 | KO, FICH logs requested |
| — | Mic background noise in V/D1, DN | Open, compare with NXDN |

## Files

- `openrtx/src/protocols/YSF/ysf.c`, `ysf_modem.c`, `ysf_modem_tables.inc`,
  `openrtx/src/rtx/OpMode_YSF.cpp`, `dv_link.c` (`ysf_rxm`, encoder
  thread), `mbe_codec.c` (`mbe_encode_ambe49`, `mbe_decode_imbe_vw`).
- `radio_C62.cpp`: C4FM deviation word 0x633; samples at M17 peak (23000
  = 2700 Hz) in wide, half in narrow. Narrow/wide only changes TX.
- Quick menu: 1 data type, 2/3 DG-ID (RX and TX together), 4 W/N.

## Test procedure

1. FT5D → C62 in V/D1, DN, VW, narrow and wide: voice, display; console
   `dv rx: C4FM call end: ...` and `C4FM FICH failed after N frames`.
2. C62 → FT5D in V/D1 and DN, narrow and wide: clean voice, `dv tx:
   silence 0`.
3. Repeater: RX the repeater output with its DG-ID; note the repeater
   model, its DG-ID setting, and copy the call end line.
4. Before blaming the modem, get a real C4FM capture (`-fy` in dsd-fme);
   the old `ysf_burst000.wav` was M17.

## Pitfalls

- Deviation words tried: 0x843 KO, 0x7c0 random, 0xf80 KO. High words
  look non-linear. Keep 0x633 and scale samples instead.
- FICH like DMR2YSF / MMDVM: CS = 2, FT = 6, FN 0..6. V/D1 Dest + Src
  only at FN 0.
- `locked` must expire 300 ms after the last frame even without text
  (another DG-ID), or the radio stays in RX.
- Data FR carries no voice: no longer offered, sent as DN.
- Repeater RX ideas not yet checked: the repeater may send DG-ID 0 or its
  own DG-ID (filter), wide mode from the repeater, timing between frames
  of a repeater output, inverted polarity.

## History

- 8 Dec: TX clipping, FICH, RX HPF removed, polarity detection, VW RX,
  DG-ID quick menu, deviation word settled at 0x633, DN TX made fast.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
