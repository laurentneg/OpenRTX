---
name: c62-dmr
description: Work on DMR on the Retevis C62 OpenRTX firmware: the Super62 receiver (DmrDemod/DmrLink/DmrStatus/DmrSpeech, OpMode_DMR), the dv_io/dmr.c transmitter, timeslots, colour code, talkgroups, contacts, RX lists, Moni CC/TG. Use before any DMR change or report.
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
| 12 Dec 2026 | RX stuck on wrong TS (keep=1 slot) | **Fix**: skip rejected slot + keep full 60 ms frame |
| 12 Dec 2026 | RX replaced by the Super62 receiver (Laurent, 5af9c24d) | **Working on the air** per Laurent |
| 22 Dec 2026 | TX TS1 (b921cbc3) and TS2 with MS syncs (ff29263e) | **OK on OpenWebRX** per Laurent |
| 13 Dec 2026 | Speech on mbevocoder (32b2cb9d), RX list + contact names (1fcd47c6) | Built, to test on the air |

## Files

Receive (since 12 Dec, from `~/Super62`):

- `openrtx/src/protocols/DMR/DmrDemod.c`: its own 4FSK receiver on the
  flat discriminator (24 kHz, RRC 0.2, 5 samples a symbol), timing,
  DC and deviation from the 48-bit sync correlation; polarity found by
  the link layer (`dmrDemod_setInverted`).
- `DmrLink.c` (slot type, EMB, BPTC, full and embedded LC, late entry,
  CSBK), `DmrFec.c`, `DmrStatus.c` (calls per slot, recent calls, slot,
  CC and talkgroup filters), `DmrVoice.c`, `DmrCrypt.c` (Enhanced
  Privacy RC4 with a channel key), `DmrSpeech.c` (soft-decision AMBE+2
  through mbevocoder's mbelib-neo API, own thread and queue).
- `openrtx/src/rtx/OpMode_DMR.cpp`: runs the receiver, writes
  `dv_rx` ("src > TGdst" with contact names) for the caller card; on PTT
  it hands over to `dv_io` (`enterDvTx`), the transmitter below.
- Filters: Moni TS, `settings.dmrSlotFilter` (3 = both slots, anything
  else = the channel's), CC of the channel unless Moni CC, talkgroups of the RX
  list and own ID unless Moni TG (`dmrStatus_setTalkgroups`).

Transmit, and Auto's detection (unchanged):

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
- Options: `C62_DMR` (on with `-DC62_MBE=ON`), `C62_DMR_VOICE` (speech,
  on with it), `C62_DMR_TX` (Super62 transmitter, **off**: it alone
  builds `lib/mbelib-neo` for its AMBE+2 encoder).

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

- An MS sync has no slot: the AnyTone showed TS2 always. TX uses MS syncs
  on TS2 (digiham knows no direct-mode sync) and direct TS1 syncs with one
  BS sync in four on TS1. Never an MS sync on TS1.
- Rejecting a wrong-slot sync must skip that 30 ms burst and keep a full
  60 ms frame in the dibit buffer. A one-slot keep window left RX stuck
  on the idle/filler slot and never locked the wanted TS.
- A DMR voice sync alone appears in D-STAR/FM noise about once a second:
  only an LC (header or embedded) confirms a call.
- Polarity is found on a header or terminator with good LC parity and kept.
- Artefacts in RX: first check decoder timing (`decode max`, `speaker
  gaps`), then slot tracking on a half-duplex source (30 ms bursts every
  60 ms), then the embedded LC wait (≈240 ms on late entry).
- Changing shared C4FM modem code changes DMR TX and NXDN 12.5 (frozen).
- One vocoder: mbevocoder decodes every mode. Do not link a second
  mbelib (lib/mbelib-neo): with `--allow-multiple-definition` the first
  definition of each function wins and the frozen modes change decoder.
- What the old dv_link receiver lacked (why the Super62 one works): a
  receiver of its own on the 48 kHz discriminator with timing from the
  sync correlation, instead of the C4FM modem's symbol clock; soft bits
  to the AMBE+2 decoder; per-slot call tracking with late entry.

## History

- 8 Dec: mode added, TS, global ID, contacts, lists, filters.
- 9 Dec: flashed (af45f0e3); RX artefacts still reported.
- 12 Dec: Laurent imports the Super62 receiver (5af9c24d): RX works.
- 13 Dec: DMR/P25 speech moved to mbevocoder, second mbelib-neo out
  (flash -62 kB); RX list and contact names restored on the card.

## Updating this skill

Follow "Updating the skills" in `c62-workflow`. In this skill: change the
State table first, then History (one dated entry per tested round, with
the commit), then Pitfalls. Never remove a *frozen* mark without a dated
line saying Laurent asked for it.
