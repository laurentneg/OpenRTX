---
name: c62-dmr
description: Work on DMR Tier I/II direct mode on the Retevis C62 OpenRTX firmware: dmr.c layer 2, timeslots, colour code, talkgroups, contacts, RX lists, Moni CC/TG, RX audio artefacts. Use before any DMR change or report.
---

# DMR on the C62

Load `c62-workflow` too. References: MMDVM hotspot (simplex), AnyTone in
direct mode, dsd-fme `-fs`.

## State

| Date | Part | State |
|---|---|---|
| 8 Dec 2026 (9-14) | RX/TX, TS, CC, TG, contacts, RX lists, Moni | Working on the air (af45f0e3) |
| 9 Dec 2026 | **RX audio artefacts** | **Open**: waiting for `dv rx: DMR end of call …` lines |
| 11 Dec 2026 | Whole mode (ui-refonte 7cb024f7) | **Not working** per Laurent |

## Files

- `openrtx/src/protocols/DMR/dmr.c`: syncs (BS, MS, direct TS1/TS2), slot
  type Golay(20,8), EMB QR(16,7), BPTC(196,96), full LC RS(12,9), embedded
  LC (4 fragments, Hamming(16,11) + 5-bit checksum), 3 AMBE+2 per burst.
- Modem: the C4FM one (RRC 0.2, 4800 sym/s), TX gain 1944 Hz outer symbol,
  word 0x1633, optional symbol window (off in C4FM) with clock integral.
- TX: continuous carrier, our burst in one slot, MMDVM PR_FILL in the
  other, direct-mode sync of the channel TS, 3 LC headers, voice
  superframes, 2 terminators.
- Settings: DMR ID global (Settings > Digital > DMR), Moni CC (default
  off), Moni TG (default on), 32 contacts, 8 RX lists. Channel: TG/ID,
  Call, CC (default 1), TS (default 2, bit 5 of flags), RX list (in the
  RAN byte). Storage version 7.
- Option `C62_DMR` (on with `-DC62_MBE=ON`).

## Test procedure

1. Hotspot → C62 (hotspot CC = channel CC): calls heard, names shown,
   copy `dv rx:` lines (decode max, speaker gaps, input late) and
   `DMR end of call`.
2. C62 → hotspot with the real DMR ID: reflector hears it; AnyTone shows
   the right TS.
3. Direct with an AnyTone, TS1 and TS2, group and private.
4. Filters: other CC ignored with Moni CC off; other TG ignored with Moni
   TG off; private for another ID ignored.
5. PC bench: 144/144 frames, no lock on 60 s of noise; Auto unchanged.

## Pitfalls

- An MS sync has no slot: the AnyTone showed TS2 always. TX uses direct
  TS1/TS2 syncs.
- A DMR voice sync alone appears in D-STAR/FM noise about once a second:
  only an LC (header or embedded) confirms a call.
- Polarity is found on a header or terminator with good LC parity and kept.
- Artefacts in RX: first check decoder timing (`decode max`, `speaker
  gaps`), then slot tracking on a half-duplex source (30 ms bursts every
  60 ms), then the embedded LC wait (≈240 ms on late entry).
- Changing shared C4FM modem code changes DMR and NXDN 12.5 (frozen).

## History

- 8 Dec: mode added, TS, global ID, contacts, lists, filters.
- 9 Dec: flashed (af45f0e3); RX artefacts still reported.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
