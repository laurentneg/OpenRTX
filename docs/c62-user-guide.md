# OpenRTX on the Retevis C62: user guide

This guide covers the OpenRTX firmware for the Retevis C62 as built from the
`c62_full_modes` branch (December 2026). It describes the keys, the screens and
every operating mode. Build and flash steps are in
`scripts/c62/README.md`; the day-to-day test log is `SUIVI.md` (French).

> Status labels used below: **Validated** = tested on the air and frozen
> (no change without an explicit request); **Working** = used on the air,
> minor issues; **Open** = known problem still being worked on;
> **Untested** = built, never tried on the air.

| Mode | RX | TX | Status |
|---|---|---|---|
| FM (wide / narrow) | yes | yes | Working |
| AM (airband) | yes | no | Working; *muffled audio on strong stations under diagnosis* |
| USB / LSB | yes | no | Validated 8 Dec |
| D-STAR | yes | yes | Working with an MMDVM hotspot; clean end of call since 20 Dec |
| NXDN 6.25 kHz (4800 bit/s) | yes | yes | Validated |
| NXDN 12.5 kHz (9600 bit/s EHR) | yes | yes | Validated 8 Dec; *to be improved* |
| dPMR | yes | yes | TX rewritten after ETSI TS 102 658 (16 Dec); *RX still on the older format*; untested on the air |
| C4FM (YSF) | yes | yes | Working; end of call confirmed on the air 22 Dec; repeater RX works on a strong enough signal. V/D1 needs a patched OpenWebRX (section 5) |
| DMR Tier I/II (direct) | yes | yes | Working in simplex and with a hotspot, TS1 and TS2 decoded by OpenWebRX (22 Dec); *no transmission through a repeater* |
| P25 Phase 1 | yes | yes | RX working; TX deviation fixed 14 Dec, to be confirmed on the air |
| M17 | yes | yes | Working (frozen) |
| TETRA (TMO and DMO) | yes | no | Working (frozen) |
| Auto (multi-mode detect) | yes | in the detected mode | Validated |

---

## 1. Keys

| Key | Short press | Long press |
|---|---|---|
| **PTT** | Transmit (not in RX-only modes: AM, USB/LSB, TETRA, Auto with nothing detected) | |
| **MONI** (side key) | Hold + another key: quick menu (section 3) | Latches the quick menu if *Macro Latch* is on |
| **P1** (F1) | Repeat last voice prompt; in lists: add | Channel summary (voice) |
| **P2** (F2) | Delete character; in lists: delete | |
| **Enter** | Open the menu; confirm | On a "last heard" line: create/open the contact |
| **Esc** | Toggle the focused side between VFO and memory; back | |
| **Up / Down** | Step frequency (VFO) or channel (memory) | Channels, Contacts, the channels of a bank: jump 15 lines, repeated while held. Other lists: go on line by line, fast, up to the end |
| **0-9** | VFO: direct frequency entry. Memory: channel number entry (`CH n_`, loads 1.5 s after the last digit or on Enter; Esc cancels) | **5** long: spectrum analyser. **1-4, 6-9** long: the shortcut of the key, none by default (section 4) |
| **\*** | Change VFO: dual watch, move the PTT/edit focus A ↔ B; single watch, swap VFO 1 / VFO 2. During a scan: stop the scan, then change VFO | **Lock / unlock the keypad** (padlock, "Locked" / "Unlocked") |
| **#** | FM: send the 1750 Hz tone while held. M17: edit destination (on release). During a scan: skip the current frequency or channel | **Start the scan** (VFO: range; memory: bank). During a scan: stop and return to the start |

**Keypad lock**: long `*`, or MONI + 9. While locked only long `*`, PTT,
MONI and, in FM, `#` (1750 Hz tone) work. While transmitting, `#` only sends
the 1750 Hz tone: holding it neither starts a scan nor copies a VFO.

**Copy a VFO** onto the other one: MONI + 0 ("A copied to B").

## 2. Main screen

### Header

*Settings > Display > Header*:

- **Compact** (default): an 11-pixel bar at the top with the mode badge (FM, NFM, AM,
  USB, LSB, DMR, NXDN, C4FM, DSTR, dPMR, M17, TETRA, AUTO), an 8-bar
  S-meter (white up to S9, red above), the value (S0…S9, S9+10…), the
  squelch level as a yellow line under the bars, the lock and the battery.
  The frequency gets the freed space.
  When the line is full, S9+20 is shortened to +20.
  A small **DW** box shows while dual watch receives both sides (*Recv*, not *Disp*),
  **R** while the channel is reversed and **M** while it is mono.
- **Full**: the original layout, S-meter at the bottom.

Each mode has its colour (DMR purple, NXDN green, C4FM cyan, D-STAR
yellow, M17 pink, dPMR blue, TETRA brick, FM grey) on the mode badge and
the caller card; orange marks the PTT side and the selected line, red
TX. All colours are in `openrtx/src/ui/default/ui_theme.c`.

### Long channel labels

A label that does not fit first switches to a smaller font (down to 8 pt),
then scrolls one character every 350 ms with a pause at each end.

With *Ch Display* on Label + frequency (+ number), the label is the large
line and the frequency a small one. In a compact dual watch panel the
number and the frequency share the top line and the label fills the panel.

### Dual watch

*Settings > Radio > Dual Watch* has three values:

- **OFF**: one VFO on screen.
- **Disp** (dual standby): both VFOs shown, the receiver stays on the side
  that has the focus; `*` moves the focus and the receiver.
- **Recv**: both VFOs shown, the receiver alternates between A and B.

With Disp or Recv the screen shows two panels, A and B. Each side comes back
after a power cycle as it was, on its VFO or its memory channel.

- The **PTT side** (the one you edit and transmit on) has a 3-pixel orange
  bar on the left and an orange letter. `*` moves the focus.
- The **side being received** has a dark green background and an RX chip.
- In compact header, a small A/B square next to the mode badge shows which
  side the receiver is listening to (green while receiving).
- In *Recv* the receiver leaves a side with no signal at once, whatever the
  mode (about 0.1 to 0.2 s by calculation). A signal is a level 6 dB over
  the noise of that side, and over the squelch in FM, AM and SSB: a weaker
  one is passed over. With a signal, analog waits for the squelch and the
  digital modes for their sync, then up to 1.5 s for DMR and TETRA, 2.5 s
  for P25 and 0.6 s for the others to name the call. A signal not taken by
  then (other talkgroup, colour code, NAC, tone) is left.
- *DW Hold* (0.5, 1 or 2 s) is the time kept on a side after a call, for
  the answer, and the longest wait for the sync of a digital signal. A call
  the channel takes holds the side while it lasts. With 0.5 s the start of
  a digital call may be missed; 1 s is safer.

### Caller card (digital calls)

During a D-STAR, NXDN, C4FM, dPMR, DMR, M17, TETRA or P25 call (also in
Auto), the screen shows a card with a border in the mode colour: callsign
or ID in large type with the call duration, the name (from the contacts),
the destination (`> TG 208`, `> ID 5678`, `> CQCQCQ`, a TETRA group label)
and a row of chips: DMR TS/CC/ID, NXDN RAN/48-96/SRC, C4FM DG-ID, D-STAR
UR/R1/R2, dPMR called ID, M17 CAN/module/link, TETRA GSSI/DMO/MCC-MNC/
Encrypted, P25 NAC/Emergency/Encrypted/Trunked. In dual
watch the card takes the whole screen, with a `VFO A/B` chip, and the panels
come back at the end of the call. While a menu, an editor or the quick menu
is open, the receiver stays on the side being edited.

A lightning bolt left of the battery shows that the charger is connected:
yellow during the charge, green once the battery is full. The green LED is on
during the charge (radio on: only in the modes that leave it free) and goes
out when the battery is full. 100% is shown only then while charging.

After the call, a **last heard** line (decoder text and age) stays under
the frequency for one hour (single VFO view). Long press **Enter** on it to
create the contact for that station, or open it if it exists.

## 3. Quick menu (MONI + key)

Hold MONI and press a digit. What the digit does depends on the mode of the
focused side.

| Key | FM | NXDN | C4FM | DMR | dPMR | Others |
|---|---|---|---|---|---|---|
| 1 | Tone: off → CTCSS on RX → TX → both → DCS on RX → TX → both | RAN +1 | Data type V/D1 → DN → VW | Group / Private | | |
| 2 | CTCSS tone or DCS code − (RX and TX) | Destination +1 | DG-ID − (RX and TX) | Colour code − | Called ID +1 | |
| 3 | CTCSS tone or DCS code + (RX and TX) | | DG-ID + | Colour code + | | |
| 4 | Wide 25 / narrow 12.5 / 6.25 kHz | 6.25 / 12.5 kHz | Wide / narrow (TX deviation) | Timeslot 1 / 2 | | |
| 5 | Next mode | Next mode | Next mode | Next mode | Next mode | Next mode |
| 6 | Power 0.5 / 1 / 2.5 / 5 W; held: the next of all levels | same | same | same | same | |
| 7 / 8 | Brightness − / + | | | | | |
| 9 | Keypad lock | | | | | |
| 0 | Copy the focused VFO to the other one | | | | | |
| Up / Down | Squelch + / − (FM, AM, USB/LSB, Auto only) | | | | | |

Mode cycle (key 5): FM → AM → USB → LSB → D-STAR → NXDN → dPMR → C4FM →
DMR → M17 → TETRA → Auto → FM.

**Channel plans** (5 held, focus on a VFO): a list to put the VFO on the
channels of Marine VHF, PMR446 or CB, or Off for free tuning. Up/Down and
the keypad then choose a channel of the plan, and the scan goes through
its channels.

**PTT + MONI in FM** sends the repeater tone burst while MONI is held. The
frequency is set in *Settings > Radio > Tone Burst*: 1750 Hz (default),
2100, 1000 or 1450 Hz.

## 4. Menu (Enter)

| Entry | Contents |
|---|---|
| Banks | "All channels" then up to 32 named banks. Enter uses the bank, `#` edits it (label, then tick its channels), P1 creates, P2 deletes (channels stay). A channel can be in several banks. VFO A and VFO B each have their own bank: Enter sets the one of the side being edited |
| Channels | The 512 memory channels. Enter loads, edit, P2 deletes. Digits jump to a channel number |

On a memory channel, **Up / Down** (and the knob) go to the next channel
there is, skipping empty slots and wrapping from the last to the first;
in a bank, to the bank's next channel. The bank of a VFO is shown with
its channel: in dual watch its name at the bottom right of the panel, or
`Bk3` (the third bank of the list) when there is no room; on the single
screen `Bk3` after the channel number. Nothing with All channels. A typed number that names an empty
slot shows `CH n empty` and the channel stays.

What is changed while on a memory channel (mode, talkgroup, D-STAR UR,
tones..., from the quick menu or *Settings*) is temporary: it lasts until a
channel is loaded, or the radio is switched off. The saved channel is only
changed by the channel editor.

**Roaming banks** (trunked networks: TETRA, DMR... with one
network on several frequencies). In the bank card (`#`), *Roaming*
sets how often the other channels of the bank are checked (Off, 15 s,
30 s, 60 s, 2 min) and *Weak sig* the level under which the signal is
weak (-120 to -100 dBm, -110 by default). Banks made before have
roaming Off. Selecting a roaming bank tunes its strongest channel. On a
channel of a roaming bank (with that bank or All channels selected),
the channel number shows `R`: while no voice is received or sent, and
2 s after it, the radio reads every channel of the bank (twice, about
20 ms a channel, receiver muted) and moves to one at least 6 dB
stronger than the current one. A check comes at the set interval, and
sooner when the signal stays weak for 3 s or the digital receiver loses
its sync 3 times in 10 s (then every 5 s, 10 s, ... up to the interval
while nothing better is found). Never during a call, a scan, the
spectrum, dual watch *Recv* or in the menus.
| Contacts | Contact database (section 6) |
| Identities | Named identities (section 7) |
| GPS | If fitted |
| Settings | Display, Radio, FM, Digital, M17, Accessibility, Key Shortcuts, Default Settings |
| Spectrum | Spectrum analyser (section 8) |
| Scan | Start scan and scan settings (section 9) |
| Apps | PC link and the apps installed on the radio (section 10) |
| Info, About | Battery, RSSI, heap, band, hardware version, charge detection input (now, and before switching on) |

**Settings > Radio**: Offset, Direction, Step, Dual Watch (OFF / Disp /
Recv), DW Hold,
Extended RX (wider receive coverage; when on, frequency stepping jumps
the 620-840 MHz gap), Tone Burst, Spectrum Cols, Spectrum Jump, Spec.
View (Spectrum / Waterfall / Both), and for the transmitter, all at 0 by
default (the level and frequency the radio always had):

Step goes from 1 kHz up; 8.33 kHz is the airband channel spacing (25/3 kHz
exactly): Up / Down always land on an airband channel, and the VFO shows the
real frequency (118.00833), not the channel name (118.010).

- **TX Freq Corr**: -1250 to +1250 Hz by 10 Hz (100 Hz on a long press),
  every mode. It moves the transmitter only, to match a hotspot that is off
  frequency; reception and the repeater offset do not change.
- **Mic Gain FM**: -6 to +6 dB, FM only.
  At 6.25 kHz the voice is also levelled: quiet speech is raised towards the
  peaks, the peaks stay where they were.
- **Mic Gain Dig**: -12 to +12 dB, every digital voice mode, M17 included.
  It comes after the automatic microphone level and is limited softly:
  louder, never clipped. A receiver with its own automatic gain, another
  C62 for one, hides most of the difference.
- **Mic Noise Red**: On by default, every digital voice mode.
  Between words the sound around the radio is turned down by up to 15 dB,
  and the automatic microphone level no longer rises on it. Noise during the
  words stays, and noise nearly as loud as the voice is hardly reduced:
  speak close to the microphone.

**Reverse** and **Mono** (Settings > Radio), for every mode, when the RX
and TX frequencies differ. *Reverse* swaps them, and the CTCSS/DCS tones in
FM: you hear the stations on the repeater input. *Mono* uses the RX
frequency for both. They last until the channel or the frequency
changes, a roaming move or a scan included, and are never saved.

**Settings > Key Shortcuts**: one setting for a long press on each of the keys 1 to 9
but 5. The list shows the keys and the setting each one changes; Enter on
a key opens the choice, the selected one large in the middle. Each long
press then goes to the setting's next value: Dual Watch (OFF, Disp,
Recv), Reverse, Mono, Squelch, Step, Power, Mode, Bandwidth, CTCSS/DCS, Tone
Burst, DW Hold, Extended RX, Ch Display, Header, Brightness, Flashlight
(the lamp next to the volume knob, off when the radio starts), Close Call
(section 8). A key with
a shortcut types its digit when it is released.

**Settings > FM**: RX Tone, RX Value, TX Tone, TX Value, Bandwidth (Wide 25 /
Narrow 12.5 / 6.25 kHz).

**Settings > Digital**: per-mode defaults: D-STAR (UR, RPT1, RPT2), NXDN
(RAN, Identity, Dst), dPMR (Identity, Called), C4FM (DG RX, DG TX, Dest,
Dev, DT), DMR (Moni CC, Moni TG, Moni TS, the channel's CC, TS, TG and RX
list, Contacts, RX lists), TETRA
(groups and their labels, lists, AFC), P25 (Follow calls, Encrypted
Show/Hide, Talkgroups All/Listed; OK turns a value over; then the NAC and
talkgroup of the channel in use, a VFO's too), callsign.

**Settings > M17**: Meta text, CAN, CAN RX check, Identity.

### Channel editor

Fields appear according to the mode: label, RX and TX frequency, mode,
**Power** (0.5 to 3.5 W by 0.5 W, then 5 W, every mode), the mode's own fields (listed in
section 5), the **Identity** for digital modes and M17, **Banks** (tick
list), **Skip scan** (Yes / No), and Save.

Text entry: the cursor starts after the last character. A key appends,
P2 deletes one character. Frequencies: Enter accepts the digits typed so
far and fills the missing zeros.

**Roaming channels** (TETRA). Set *Roaming* to a bank and the channel no
longer has a frequency of its own: it follows the TETRA channels of that
bank as a roaming bank does, even when the bank's own roaming is Off,
and keeps its name, its groups, its ISSI and its power. One bank of
sites is enough for as many channels as there are groups to listen to.
*Off* makes it a plain channel again. A bank with no TETRA channel is
refused ("No TETRA in bank"). The memory scan and the spectrum skip
these channels: they read the sites themselves.

**GSSI** (TETRA) listens to one group typed there, without making a
list; 0 goes back to the group list. It is also in *Settings > Digital >
TETRA*.

DMR, P25 and dPMR each keep their own talkgroup (or called ID) in a
channel or a VFO: changing the mode brings back the one of the new mode.

Numbers (IDs, talkgroups, colour codes, C4FM DG-IDs, NXDN RAN, P25 NAC,
M17 CAN, TETRA ISSI and GSSIs),
in the settings and the channel editor: Enter, then Up/Down to step or
the keypad to type. The first digit replaces the value, the next ones
are added. A digit that would go past the field's maximum is refused
with a bubble ("Max 127"); Enter takes the value (a talkgroup of 0 is
refused, "Min 1"); Esc puts back the value from before the edit.

Saving the Auto VFO into a channel stores the detected mode and its
settings.

## 5. Modes

### FM

Wide (25 kHz), narrow (12.5 kHz) or 6.25 kHz, CTCSS and DCS, repeater
offset (*Settings > Radio > Offset / Direction*). Tone burst with PTT + MONI, or
hold `#`.

**CTCSS and DCS**, in the channel editor and *Settings > FM*: choose the
kind first (*RX Tone*, *TX Tone*: Off, CTCSS, DCS N or DCS I), then the
tone or the code (*RX Value*, *TX Value*). RX and TX are set apart, and may
be of different kinds. DCS N is the normal polarity, DCS I the inverted
one; there are 104 codes, 023 to 754. With a tone on RX the squelch opens
only on that tone.

**6.25 kHz** (badge `FM6.25`) receives through a narrower filter and sends
with half the deviation of the two others, voice, CTCSS and tone burst
alike. The width on the air has not been measured yet: check it with an SDR
before using it between busy channels. The digital modes keep their own
width.

**Power**: the levels are settings of the amplifier drive, not measured
watts. 4 and 4.5 W (codeplug editors) give the same output as 5 W, the drive
being limited.

In CHIRP a 6.25 kHz channel has the mode NFM and *FM 6.25 kHz* ticked under
its *OpenRTX* properties; in the CSV files, `NFM` and `6.25` in the
`Bandwidth` column.

### AM (airband)

Receive only. The BK4819 hardware AGC is used with a low-gain table so
strong carriers do not saturate, and a 4th-order 2.8 kHz low-pass removes
hiss above the voice band. Set the squelch low for weak stations.
*Known report (9 Dec): audio sounds muffled on some signals; under study.*

### USB / LSB

Receive only. Set the squelch to 0 or low: SSB has no carrier, the meter
only moves with the voice. Same AGC as AM, AF gain 6 dB lower. Use a 100 Hz
or smaller step to tune voices in.

### D-STAR

Fields: UR (usually `CQCQCQ`), RPT1, RPT2; your callsign and suffix come
from the identity. Through an MMDVM hotspot:

- RPT1 = hotspot callsign with the module in the **8th** position
  (`F4XXX  B`), RPT2 = same callsign with `G` (`F4XXX  G`). The firmware
  re-places the module in 8th position if you type it earlier.
- The header is sent with the repeater flag whenever RPT1 is neither empty
  nor `DIRECT`.

Receive: header, late entry on the data sync, slow-data text message,
end-of-call pattern. RX polarity is detected by itself.

Transmit: after PTT is released the call goes on to the end of its
superframe, in silence (up to 400 ms), then sends its end pattern three
times.

### NXDN

Fields: RAN, Dst (group), BW (6.25 / 12.5 kHz), Identity. The source ID
always comes from the channel's identity (or the default identity).

- **6.25 kHz** (NXDN48, AMBE+2 EHR): validated RX and TX against an
  AnyTone 890.
- **12.5 kHz** (NXDN96, 9600 bit/s): same vocoder, validated RX and TX.
  Display shows `NXDN 12.5 R..`.

### C4FM (YSF)

Fields: DG RX, DG TX, Dest, Dev (W/N, TX deviation only), DT (data type).

| Data type | TX | RX |
|---|---|---|
| V/D1 (DN-like half rate, AMBE+2) | yes (OpenWebRX does not play V/D1: digiham bug) | yes |
| DN | yes | yes |
| VW (voice full rate, IMBE) | yes | yes |
| Data FR | no longer offered (no voice); a channel that holds it sends DN | no voice |

Validated simplex with a Yaesu FT5D, narrow and wide. Repeater RX works
when the signal is strong enough; the callsign is also read from the
communication frames, so a late entry shows it (before that the card shows
`DG-ID n` and "No callsign yet"). To hear V/D1 on OpenWebRX, build its
digiham with `scripts/c62/openwebrx/digiham-ysf-vd1.patch`. The quick menu key 2/3 sets RX and TX
DG-ID together.

### DMR (Tier I/II direct)

Settings > Digital > DMR:

- The DMR ID is the identity's (Settings > Digital > Identities).
- **Moni CC**: on = accept any colour code.
- **Moni TG**: on = hear every talkgroup (default on).
- **Moni TS**: off (default) = hear only the timeslot of the channel or the
  VFO, the one it transmits on; on = hear both. The slot is known from
  a repeater's CACH (when its parity passes) or the direct mode TS1/TS2
  syncs. A simplex hotspot or a radio in plain direct mode sends no slot:
  its calls pass whatever the setting.
- **Colour code**, **Timeslot**, **Talkgroup**: those of the channel in use,
  a VFO's too (the only place a VFO's colour code is set). Enter, then
  digits or Up/Down (the talkgroup steps through the contacts), Enter to
  keep, Esc to put the old value back. "-" when the channel in use is not
  DMR.
- **RX list**: None or one of the 8 lists, for the channel in use (a VFO's
  too); Enter steps through them. With Moni TG off the channel hears its
  talkgroup and the list's.
- **Contacts**: 32 entries (ID, Group/Private, name).
- **RX lists**: 8 lists of talkgroups.
- **Rpt timing**: through a repeater or a duplex hotspot, when the radio
  transmits in its slot after the downlink (50 ms by default; 40 to 60 ms
  gave the right timeslot on a duplex MMDVM hotspot).
- **TS gate**: Off, or the delay from the transmit stream to the air. On,
  the PA is keyed only in the radio's own slot, so the other timeslot
  stays free for another station (around 40 ms works best; Off gives the
  lowest BER).
- **Reply hold**: how long the call heard keeps the speaker and the screen
  after it ends (5 s by default, up to 30 s, or Off). During that time the other timeslot
  does not take over, and the PTT answers that call: its timeslot and its
  talkgroup (or its caller, for a private call), if it is one of the
  channel's (its TG, its RX list, or a private call to your ID). A call
  heard only through Moni TG is kept but not answered: the PTT stays on
  the channel.
- **Other TS**: On (default) shows the other timeslot's activity in small
  under the talkgroup line ("TS1 TG91 F4ABC": its talkgroup and its
  caller, the callsign from the contacts or else the ID), without playing
  it. With Moni TS off it is still shown (in amber under the frequency
  when the channel's timeslot is free), so you know whether to change
  channel.

Channel fields: TG/ID (Up/Down picks from contacts, digits type an ID),
Call (Group/Private), CC (default 1), TS (default 2, as an MMDVM simplex
hotspot), RX list.

**Through a repeater or a duplex hotspot** (TX frequency not the RX one),
a PTT first wakes it with a BS_Dwn_Act CSBK and waits up to 1.2 s for its
downlink; then the voice goes out in the channel's timeslot, timed on the
downlink (Rpt timing). If the downlink never comes, the radio does not
transmit: three beeps and "No repeater", until the PTT is released.

**Both timeslots busy.** With Moni TS on, the call heard first keeps the
speaker; the channel's own timeslot goes first when both start together
or after a change of channel (which drops the held call and the Reply
hold). A short press of **#** during a DMR call listens to the other
timeslot when it is busy (a beep and "TS1" or "TS2"), and another # goes
back. The call chosen that way is played whatever Moni TS and Moni TG
(its colour code must still match), and the PTT answers it, even a
talkgroup outside the RX list, until its Reply hold is over. The amber
chips and the amber talkgroup background mark a timeslot or talkgroup
other than the channel's.

In simplex the radio transmits a continuous carrier (like MMDVM_HS in
DMO). TS2, the default, uses the mobile (MS) syncs a simplex hotspot
expects; TS1 uses direct-mode syncs with a repeater sync now and then,
and a simplex hotspot ignores it. With Moni CC off only the
channel's colour code is heard. With Moni TG off you only hear the channel
TG, the TGs of its RX list, and private calls to your ID; a call joined
late stays silent until its link control names it. A call the filter drops
shows nothing (no card, no "CC n"), plays nothing and does not stop the
scan.

### dPMR

Fields: Called ID, Identity (the own ID comes from the identity). The
transmitter follows ETSI TS 102 658; the receiver still expects the older
format, so two C62 do not hear each other. Not tested on the air yet.

### M17

Destination module edited with `#` (then a digit key for the letter and
Enter; `#` again for all). On a memory channel the change lasts until
another channel is loaded: the saved channel keeps its module. CAN in
the channel and *Settings > M17*. The source callsign comes from the channel's identity
(Identity line in the channel editor and in *Settings > M17*), otherwise
from the settings callsign.

### TETRA (receive only)

Receives a TETRA TMO downlink (base station) and DMO (direct mode), and
plays clear speech. The green LED means locked to a cell. Details in
`scripts/c62/README.md` section 5.

While a call is heard, the calls on the other timeslots of the carrier
are listed in small under the group line (timeslot, GSSI, talker, or
"busy" / "encrypted" when nothing more is known), without
being played.

*Settings > Digital > TETRA > Groups*: 16 groups (GSSI and a label of up
to 16 characters, shown on the caller card). On a filled slot, OK edits
the label and a long OK the GSSI; on an empty one, OK asks the GSSI then
the label. P1 edits the label, P2 empties the slot.

### P25 (Phase 1)

Receives conventional and trunked Phase 1 (following voice grants unless
*Follow calls* is off) and shows Phase 2 grants. Channel fields: **NAC**
(hexadecimal, keypad letters A to F; a channel left at the default sends
$293 and hears every NAC, another NAC hears only its own) and **TG**. A VFO
sets them in Settings > Digital > P25 (NAC: digits, Up/Down for A to F, 000
for the default) or in the quick menu (1: NAC default or $293, 2/3: TG).
A call shows its card (unit, TG, NAC, Emergency, Encrypted).

For an MMDVM hotspot (Pi-Star), compare with its configuration: *P25 NAC*
(293 by default) must be the channel's NAC (or the default), the talkgroup
one that P25Gateway knows (10200, 91...), and your DMR ID (the unit ID
sent) a valid RadioID number.

**PTT** on a conventional channel transmits: header, voice frames (IMBE,
the C4FM VW encoder) and terminator, with the NAC and TG of the channel
and your DMR ID as the unit ID. Not on a trunked control channel. The
screens name the mode "P25 NAC293 TG1234" (no NAC when it is the default).

### Auto

Receive-only scanner of modes on one frequency: D-STAR, NXDN 6.25, C4FM,
DMR, M17 and FM run on the same samples. The first mode with a confirmed call
takes over until 300 ms after the end of the call. DMR is confirmed by its
link control, or on a weak signal by three voice syncs 360 ms apart; the
DMR mode's receiver then takes the call (every CC, TG and slot) until the
signal has been gone 2 s.

- FM is opened only after 500 ms of carrier with no digital sync.
- The last mode heard on the frequency opens on its first sync next time.
- The detected settings are kept until another mode or a frequency change
  (D-STAR RPT1/RPT2 swapped for a repeater output, NXDN RAN and group,
  C4FM DG-ID, DMR CC/TS/TG or the caller of a private call).
- **PTT** transmits in the detected mode with those settings. With nothing
  detected, PTT is refused with a beep.
- M17 is found by its syncs, then received by the M17 mode whatever the
  CAN; PTT answers on the module heard. *Open: M17 reported silent in Auto
  on the air.*
- RAN, DG-ID and DMR slot filters are ignored. NXDN 12.5, dPMR, P25
  and TETRA are not part of Auto.

## 6. Contacts

Menu > Contacts. The database holds up to 9,308 contacts imported from a
computer, plus up to 96 changes made on the radio (added, edited or deleted
entries, kept in a journal that survives reboots and re-imports done with
`--keep-journal`).

- List (edited contacts first), search by callsign with the keypad.
- Contact card: Enter edits, P2 deletes (with confirmation), Up/Down moves
  to the next one, P1 adds.
- The caller card uses the database for callsign, "name, city" and the
  TG or correspondent name. The 32 DMR contacts of *Settings > Digital >
  DMR* have priority.

Import (computer, radio in burn mode):

```bash
python3 scripts/c62_contacts.py build contacts.csv contacts.bin
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v 0x2c0000 contacts.bin
```

The CSV is AnyTone's "Digital Contact List", with an optional `Mode` column
(DMR by default, NXDN, dPMR, YSF, DSTAR, M17, TETRA).
`c62_contacts.py export` reads a dump back with the radio's changes.
Warning: `c62_chirp.py import` without `--from` erases the contacts.

## 7. Identities

Menu > Identities. An identity groups a label, callsign (D-STAR MY, C4FM
source), D-STAR suffix, DMR ID, NXDN source, dPMR ID and TETRA ISSI. Up to
8; one is the default (star). On first boot the old global values become
identity 1 "Default", so nothing changes on the air.

- Enter opens an identity, `#` makes it the default, P1 adds, P2 deletes
  (refused for the default and for an identity still used by channels).
- Each digital channel has an *Identity* field (0 = default). A value set
  directly in the channel (NXDN source, dPMR ID) wins over the identity.
- M17 uses the callsign of the default identity; TETRA uses the channel
  ISSI.

## 8. Spectrum analyser

Long press **5** on the main screen, or Menu > Spectrum. Started from a
memory channel, each column is one valid channel of the bank (channels
marked *Skip scan* left out), centred and cyclic.

| Key | Action |
|---|---|
| Enter / Menu | Leave with the VFO (or channel) on the centre column |
| Esc | Leave and go back to the starting frequency |
| 5 | Undo everything since the analyser was opened |
| P1 / P2 | Fewer / more columns (19, 39, 79, 159) |
| 1 / 3, Up / Down, Left / Right | Move one column |
| 4 / 6 | Jump N columns (*Spectrum Jump*, 2-50, default 15); held: repeats every 400 ms, stops at the band edge |
| 7 / 9 | Finer / wider step (VFO only) |
| 2 / 8 | Vertical range 80 / 60 / 40 / 20 dB |
| # | **Freeze (HOLD)** and listen to the centre column, in the mode of the starting VFO or channel (AM, USB, LSB, otherwise FM); press again to resume the sweep |
| * | Set the **squelch bar**: Up/Down or 1/3 by 1 dB, 2/8 by 5 dB, `#` removes it, `*`, Enter or Esc when done (closes by itself after 6 s). Held: bar on / off |
| 0 | View: spectrum bars, waterfall, or both (bars above the waterfall); kept like *Spec. View* in Settings > Radio |

The bottom line shows the step, the column count (x19…x159) and SCAN/HOLD
(HOLD AM / USB / LSB when listening in those modes).

**Squelch bar.** A dotted orange line, in dBm. A column that rises over it
stops the sweep and is listened to in its own mode (in a memory spectrum,
the channel's; digital ones through the Auto receiver, without RAN, CC or
talkgroup filter; TETRA in FM) until its level stays 3 dB under the bar for
2 s. Its frequency or channel name shows in magenta. Enter keeps it; `#`
goes on and ignores that column until it falls under the bar again (for a
carrier that never stops). The first and last frequencies of the sweep are
printed above the plot.

**Waterfall.** One line per complete sweep, newest at the top. The
colour is the signal strength alone, on a fixed scale from -130 dBm
(black) through blue (receiver noise), cyan and yellow to red (-60 dBm
and above); the 2 / 8 range does not change it. It slides with the
centre and starts again after a zoom or a column change. It stops while
HOLD listens. With both views the bars take the upper half on a
compressed (square-root) scale, so weak signals stay visible and strong
ones no longer fill the height.

**Memory channels.** From the VFO, the centre frequency of a memory
channel shows the channel name in yellow, with the MHz on the right.
A cyan tick above the plot marks every column that holds a memory
channel (every channel, banks and *Skip scan* ignored). With the
waterfall alone, the same strip shows the centre (yellow) and the sweep
position (green).

### Close Call

Menu > Close Call, or the *Close Call* shortcut (section 4). It looks for a
strong transmitter near by without knowing its frequency, in 136-174 and
400-480 MHz. The captures are listed by strength, in dBm, and the strongest
one is listened to in Auto: FM, or the digital mode found, shown next to its
level.

| Key | Action |
|---|---|
| Up / Down, knob | Listen to another capture of the list |
| # | Pass over the one heard and look for another; it is not captured again until Close Call is opened again |
| Enter | Leave with the VFO on the frequency heard, in the mode found |
| * | Save it: the channel list opens on the first free channel. Up / Down picks another free one, Enter asks for the label, Esc goes back. A channel in use is never replaced |
| 0 | Bands: VHF+UHF, VHF, UHF (the search starts again) |
| Esc | Leave, everything as before |

The radio chip's frequency counter answers in a fraction of a second, for the
strongest signal only. In turn with it, a sweep of the band finds the others,
more slowly: about 11 s for VHF alone, 24 s for UHF alone, twice that for
both. A capture must stand 20 dB over the noise. Nothing else is received
while searching. Portable DMR and TETRA radios transmit in short bursts and
may be missed. Transmission is off on this screen.

## 9. Scan

Long press **#** on the main screen, or Menu > Scan > Start scan. In VFO
the radio scans a frequency range; on a memory channel it scans the
current bank, every mode included.

| Key during a scan | Action |
|---|---|
| # short | Skip the current frequency or channel until the end of the scan |
| # long | Stop and return to the start |
| Esc | Return to the start |
| Enter | Stop and keep the current frequency or channel |
| Up / Down | Next / previous |
| P1 / P2 (VFO scan) | Previous / next range (None included), name shown 1.5 s |
| P1 (memory scan) | Next bank (All channels included); it becomes the bank of the VFO being scanned |
| P2 (memory scan) | Exclude the channel held |
| * short | Stop the scan and change VFO |
| PTT | Back to the starting channel (or the stopped one), transmit, resume 5 s after |

A SCAN chip (orange: sweeping, green: signal, grey: confirming or
countdown) and a progress bar under the channel text show the scan. In dual watch the scan runs on
the focused side; the other side is still checked between batches.

Menu > Scan:

- **Stop on**: Signal (squelch, tone, a digital call the channel takes;
  default) or Carrier (any signal). With Signal, DMR stops only on a call
  that passes the colour code, slot and talkgroup filter, C4FM only on the
  channel's DG-ID, P25 only on the channel's NAC. DMR and P25 candidates get
  1.5 s to name their call. With Carrier, a digital channel holds while its
  signal stays above the threshold, whatever it carries.
- **Resume**: 5 s (default), 2 s or Never.
- **Ranges**: up to 16 named ranges (10 characters, low and high edge,
  step = VFO step or a fixed one). Preset: 2 m, 70 cm, Air (118-137),
  PMR446, Marine VHF. Enter edits, P1 adds, P2 deletes, `#` makes it the
  default.
- **Default range**: None (the whole band the receiver accepts around the
  VFO, in steps counted from the VFO frequency) or one of the ranges, from
  its low edge.

Channels with *Skip scan* = Yes are left out of the memory scan and of the
memory spectrum. Digital channels are probed with a lower threshold (noise
floor + 6 dB) so weak digital signals still stop the scan.

## 10. Apps (Menu > Apps)

**PC link** is part of the firmware: CHIRP, C62 Studio and the scripts talk
to the radio on the programming cable while it is open.

The other apps are small programs kept apart from the firmware, up to 8 of
them. Build them with `scripts/c62/build_apps.sh`, then install the `.capp`
files from the *Apps* tab of C62 Studio or with `scripts/c62/c62_apps.py`,
the radio in PC link. No reboot, and a firmware flash keeps them. Details
and how to write one: `apps/README.md`.

| App | Use |
|---|---|
| **Sonde M20** | Meteomodem M20 radiosondes (decoder from the UV-K1/K5 firmware by F4HWN): ID, position, altitude, speeds, heading, temperature, humidity. Up / Down: 5 kHz; 4: re-centre; 6: serial output on the cable |
| **KISS TNC** | 1200 baud AFSK packet TNC (from the UV-K1/K5 app by F4WAT and F4HWN) over the cable, for APRSdroid or any KISS client. **The PTT key does nothing** while it runs; only AX.25 frames from the host are sent. 2: test frame to the host; 3: receive only; 4: baud rate |
| **POCSAG** | Text pages at 512, 1200 and 2400 baud at the same time. Up / Down: scroll and browse; 0: delete the page (held: all) |

Esc leaves an app.

## 11. Storage, codeplug and backup

- Settings, VFOs and channels: `0x2B0000` (two copies, written about one
  second after a change, never while transmitting or receiving). Scan
  ranges and banks: offset `0xE000` of the partition. Identities:
  `0x2BC000`. Contacts journal and
  image: `0x2C0000`.
- Never write `0x3B0000` or `0x3C0000` (calibration, unique per radio).
- Back up the full 4 MiB flash before any first flash and keep it: a radio
  can only be restored from **its own** backup.
- CHIRP: Help > Enable Developer Mode, then File > Load Module and pick
  `chirp_c62_openrtx_single.py` (`scripts/make_chirp_module.py` builds it).
  Every mode can be chosen: CHIRP's names, and DIG for M17, TETRA and
  dPMR (the channel's *OpenMode* says which). A channel's Properties hold
  the fields of its mode, its identity and its banks. The Settings tab
  holds the radio and digital settings, the key shortcuts, DMR contacts
  and RX lists, TETRA groups and lists, identities, banks (with their
  roaming) and scan ranges. The contacts database is handled by
  `scripts/c62_contacts.py`.
- The callsign and the DMR ID are those of the identities. C62 Studio and
  CHIRP show the radio's own ones, from before, only for a codeplug
  without identities; otherwise they follow the default identity.
- Channels as CSV (CHIRP-like columns, plus `OpenMode`, `Identity`, `Skip`,
  `Banks` separated by `;`, `Roaming`: the bank a roaming channel follows,
  `Gssi`):
  `scripts/c62_chirp.py export|import`, with `--from` to keep the rest of
  the dump.
- 512 memory channels: CHIRP shows locations 1 to 512, and C62 Studio
  and the CSV tools read and write all of them. A radio on an older
  firmware keeps only channels 1 to 64.
- 32 banks: an older firmware still reads the first ten as long as banks
  11 to 32 are empty. Once one of them is used it finds neither the banks
  nor the scan ranges. Older C62 Studio and CHIRP modules know ten.

## 12. Console

`picocom -b 115200 /dev/ttyUSB0` shows the log. Useful lines while testing
digital modes:

- `dv tx: superframes N, silence N, thread N ms`: encoder health. `silence`
  should be 0 and `thread` under the frame time (20 ms).
- `dv rx: ... decode max N ms, speaker gaps N, input late N`: decoder
  health; `decode max` under 20 ms, gaps near 0.
- `dv tx: mic peak … rms … clipped …`: microphone level in digital TX
  (full scale 32767).
- `dv rx: D-STAR header, polarity normal|inverted`, `D-STAR end of call
  after N frames`, `C4FM call end: ...`, `DMR end of call ...`.
- `dv auto: locked on N` (0 D-STAR, 1 NXDN, 3 C4FM, 4 DMR), `dv auto: end
  of N`, `dv auto: FM peak in … out …`.
