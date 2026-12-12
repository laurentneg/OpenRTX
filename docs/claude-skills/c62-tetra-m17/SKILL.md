---
name: c62-tetra-m17
description: Rules for the TETRA receive mode and M17 on the Retevis C62 OpenRTX firmware. Both work and must not be modified; use this when a change could touch their code paths or when Laurent reports a TETRA/M17 problem.
---

# TETRA and M17 on the C62 (do not modify)

Load `c62-workflow` too.

## State

| Mode | State |
|---|---|
| M17 | Working. **Do not modify** (standing rule in SUIVI.md) |
| TETRA TMO and DMO RX, clear speech | Working. **Do not modify** |

## Scope to protect

- M17: `OpMode_M17`, the M17 modulator/demodulator, the flat RX path used
  in M17 mode (`flatMode()` in `radio_C62.cpp`, REG_43 0x7e28, AF bypass).
  The baseband dump relies on M17 mode being flat.
- TETRA: `openrtx/src/protocols/TETRA/` (`TetraDemod.c`, `TetraBurst.c`),
  libtetra, OpenACELP, `CONFIG_TETRA_EQ_INIT` in `hwconfig.h`, the
  TETRA screens. Build options `C62_TETRA`, `C62_TETRA_SPEECH`.
- UI: the new UI may change colours of the TETRA and M17 screens only.

## If a shared change is unavoidable

Explain to Laurent why, get his yes, then test: M17 echo/QSO with a
reference radio; TETRA lock on a cell (`e` 10-20 %, `o0`), SDS text,
clear speech; DMO call. Offline: `tests/platform/c62_tetra_host.c` on a
capture.

## Details

Full TETRA documentation: `scripts/c62/README.md` section 5; remote
control for test builds (`-DC62_REMOTE=ON`, PTT disabled) in section 6.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
