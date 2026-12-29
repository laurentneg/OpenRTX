<!--
 - SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 -
 - SPDX-License-Identifier: GPL-3.0-or-later
-->

# Retevis C62

This target is based on the ListenAI CSK6011B (CSK6 family) SoC.

## Building

For the following commands enter shell with the ListenAI environment

```bash
lisa zep exec bash
````

The C62 is a Zephyr target. It is built via `west` but wrapped through `meson` for convenience:

```bash
rm -rf build
meson setup build
meson compile -C build openrtx_c62
```

The build will automatically run `west update --group-filter +csk6` to fetch
CSK6-specific Zephyr modules (AF, FreeRTOS shims, LSF, URPC) before compiling.

Alternatively, using `west` directly:

```bash
west build -b c62 -d build .
```

### DSP firmware

OpenRTX does not boot without the ListenAI DSP firmware, flashed at
`0x100000`, and the image must match the audio code. The build pins it by
hash and places it in `build/zephyr/dsp_firmware.bin`, next to `zephyr.bin`:

| | |
|---|---|
| Source | [`OpenRTX/lsf-zephyr-sdk`](https://github.com/OpenRTX/lsf-zephyr-sdk) `2ac60552` (branch `feature/6012_nano_recorder_48k`), `resources/dsp_firmware.bin` |
| Size | 466,832 bytes (48 kHz audio) |
| sha256 | `9579b617f048c646465118f6d0b9e1b765b4d7d811ff9c8649c5754fe45a8903` |

By default it is downloaded while configuring. For offline builds, point the
`C62_DSP_FIRMWARE` environment variable (or CMake variable) at a local copy,
relative to the repository root or absolute; the build fails if its hash
differs.

## Simulator

`openrtx_linux_c62` shows the C62 screen (160×128, RGB565) and the same
menus, including TETRA and without GPS or the clock. It does not
demodulate TETRA audio. Check the display here before flashing with
cskburn.

```bash
meson setup build_linux
meson compile -C build_linux openrtx_linux_c62
./build_linux/openrtx_linux_c62
```

Keys: 0-9, Enter, Escape, Up, Down. Keypad `*` is `*`, `#` is F3.
F1 is F1 or `n`, F2 is F2 or `b`, the side key is `m`.

## Flashing

> **Warning:** This may brick your device! Use at your own risk!

cskburn talks to the boot ROM in burn mode: radio off, hold the lower side
key, power on, release; the screen stays dark. cskburn resets the radio after
each command, so enter burn mode again before every one, and don't press the
main PTT while it runs: it shares the boot ROM's UART RX line.

Back up the whole 4 MiB flash first, and only ever restore a radio from its
own backup: the OEM firmware is bound to the chip, and the data at `0x3b0000`
is unique to each radio.

```bash
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v --read 0x0:0x400000:backup.bin
```

Then write both images in one session:

```bash
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v --verify-all \
    0x100000 build/zephyr/dsp_firmware.bin \
    0x000000 build/zephyr/zephyr.bin
```

## Codeplug and CHIRP

Settings, VFOs and channels live in `storage_partition` at `0x2B0000`
(640 KiB). The firmware keeps two copies there and writes the inactive
one about a second after a change. Do not write `0x3B0000` or
`0x3C0000`.

### In-app CHIRP driver (PC link)

`scripts/chirp_c62_openrtx.py` is a loadable CHIRP module (Clone Mode).
Keep `c62_chirp.py` and `c62_codeplug.py` beside it.

**Preferred (radio ON, like a CPS):**

1. On the radio: Menu → Apps → **PC link** (“Waiting for CHIRP”).
2. Install CHIRP → Help → Enable Developer Mode → restart.
3. File → Load Module… → `scripts/chirp_c62_openrtx.py`.
4. Radio → Download / Upload → **Retevis / C62 OpenRTX**, port of the
   programming cable (115200). Upload reboots the radio; open PC link
   again before the next transfer.

CLI without CHIRP:

```bash
python3 scripts/c62_codeplug.py -p /dev/ttyUSB0 read  c62-storage.bin
python3 scripts/c62_codeplug.py -p COM3          write c62-storage.bin
```

**Fallback:** if PC link does not answer, the module uses `cskburn` in
burn mode (power off, hold lower side key, power on, screen dark). Put
`cskburn` / `cskburn.exe` on `PATH`.

OpenRTX extras (M17 / TETRA, CAN, Module, Identity, Banks) are under
each memory’s Extra settings. FM / NFM / AM, CTCSS and DCS use the normal
CHIRP columns.

### CSV helper (no CHIRP UI)

Read the partition, turn it into a CSV, edit it, and write the partition
back. The CSV follows CHIRP's generic columns. `OpenMode` is `FM`,
`M17` or `T`, with `Can` and `Module` for M17. `Identity` is the
identity the channel transmits with: `0` or empty for the default
identity, `1` to `8` for an identity of Menu > Identities. A leading
`# Callsign,...` line carries the radio callsign; `# Identity n,...`
lines list the identities of the dump, for reading only. A CSV without
the `Identity` column, or a dump made before the identities, reads with
every channel on the default identity.

```bash
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v \
    --read 0x2b0000:0xa0000:c62-storage.bin
python3 scripts/c62_chirp.py export c62-storage.bin channels.csv
python3 scripts/c62_chirp.py import channels.csv c62-storage.bin \
    --from c62-storage.bin
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v \
    0x2b0000 c62-storage.bin
```

`import` without `--from` builds a new partition and leaves the VFOs at
the default frequency. With `--from`, the rest of the dump is kept:
VFOs, settings, identities, contacts. `export` reads the images of
every firmware version so far. The image is only the storage partition: flashing
it does not replace the firmware or the calibration.

### Storage partition layout

| Offset in partition | Flash      | Size    | Content                          |
|---------------------|------------|---------|----------------------------------|
| `0x00000`           | `0x2B0000` | 16 KiB  | EEPROM window of the stock firmware |
| `0x04000`           | `0x2B4000` | 24 KiB  | Settings and VFOs (and channels 1-64 for older firmware), two copies |
| `0x0C000`           | `0x2BC000` | 8 KiB   | Identities and the identity of each channel, two copies |
| `0x0E000`           | `0x2BE000` | 8 KiB   | Scan lists: VFO scan ranges, banks, Skip scan, two copies |
| `0x10000`           | `0x2C0000` | 16 KiB  | Contacts edited on the radio     |
| `0x14000`           | `0x2C4000` | 400 KiB | Imported contacts database       |
| `0x78000`           | `0x328000` | 160 KiB | 512 memory channels, 20 groups of 26, two pages each |

The C62 has no external flash: the 4 MiB internal flash holds the
firmware (1 MiB), the DSP firmware (1 MiB), the factory areas and this
partition. The first 64 KiB hold the settings, the identities and the
scan lists; the memory channels have their own area at the end. The CSV carries the banks and Skip scan of each channel
(columns Banks, labels separated by `;`, and Skip, `S` as in CHIRP);
without these columns `import --from` keeps the dump's. The ranges
are not in the CSV: `import --from` keeps them, an `import` without it
leaves the preset ranges.

### Memory channels

The radio has 512 memory channels. Each group of 26 channels has two
4 KiB pages (`OCH1`, `platform/drivers/NVM/c62_chan_area.h`): the page
with the higher sequence and a good CRC is live, and a change rewrites
only the other page of its group, a second after the last change and
never while the radio transmits or receives. Each record is the channel
(153 bytes: 100-byte channel, 52-byte digital fields, identity).

On the first boot of this firmware, the 64 channels of the storage image
and their identities are copied to the channel area; the image itself is
not changed, so an older firmware still boots with its 64 channels. The
copy writes group 0 last: a power cut during it starts it again at the
next boot. CHIRP, `c62_chirp.py` and C62 Studio read the channel area
(or the 64 channels of an older dump), write it, and copy channels 1-64
back to the image. Banks and Skip scan cover the 512 channels: channels
1-128 where an older firmware keeps them, 129-512 after, in the scan
lists area. The PC link hello gives the offset and size of the channel
area (bytes 21-28).

An `import` without `--from` erases the whole partition, contacts
included. Read the partition first and pass it with `--from`, or write
the contacts again afterwards.

## Display

The header is compact (mode badge and S-meter in an 11 px bar) unless
Settings > Display > Header is set to Full. Badges and edges take the
colour of their mode (DMR violet, NXDN green, C4FM cyan, D-STAR yellow,
M17 pink, dPMR blue, TETRA brick, analog grey) and an orange stripe
marks the selected menu row. All colours are in
`openrtx/src/ui/default/ui_theme.c`.

## Identities

An identity is what the radio sends as its own address: a label, the
callsign (D-STAR MY and C4FM source), the D-STAR suffix, the DMR ID,
the NXDN source, the dPMR own ID and a TETRA ISSI. Up to 8 are kept in
Menu > Identities; the star marks the default one.

- OK opens the identity card, one field per line. An empty field takes
  the value of the default identity, shown in grey.
- `#` makes the selected identity the default.
- P1 adds an identity, P2 deletes one after a confirmation. The default
  and an identity used by a channel cannot be deleted: the radio says how
  many channels use it.

Each memory channel has an Identity line in its editor, in the modes
that send an own address: D-STAR, NXDN, dPMR, C4FM, DMR and Auto.
`(default)` follows whichever identity is the default. When the radio
transmits, it takes in order the channel's own value (NXDN source or
dPMR own ID other than 0), then the channel's identity, then the default
identity.

On the first start with identities, the radio makes identity 1
"Default" from its callsign, DMR ID, D-STAR suffix, NXDN source and dPMR
ID: nothing changes on the air. The default identity and the settings
stay in step: editing the callsign in Settings or the DMR ID in Settings
> DMR changes the default identity, and the other way round.

M17 sends the callsign of the settings, that is the default identity's,
and TETRA the ISSI of the channel: the identity of a channel does not
change them.

## Contacts

The radio looks up names for DMR, NXDN, dPMR, C4FM and D-STAR calls in a
contacts database. Its source is an AnyTone "Digital Contact List" CSV
(`Radio ID`, `Callsign`, `Name`, `City`, `Call Type`, `Call Alert`, ...).
An optional `Mode` column (`DMR`, `NXDN`, `dPMR`, `YSF`, `DSTAR`, `M17`,
`TETRA`) adds contacts of other modes; rows without it are DMR. Names
lose their accents, callsigns keep 8 characters, names 16 and cities 12.
The radio holds up to 9,308 contacts (9,751 with `--no-index`, which
turns off callsign search): the memory channels take the end of the
partition.

```bash
# Live (radio ON, Menu > Apps > PC link):
python3 scripts/c62_contacts.py build contacts.csv -p /dev/ttyUSB0
# or burn mode:
python3 scripts/c62_contacts.py build contacts.csv contacts.bin
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v 0x2c0000 contacts.bin
```

This replaces the contacts and drops the edits made on the radio. To
keep them, export first: `export` reads a flash dump, the storage
partition or a built image and applies the radio's edits.

```bash
# Live:
python3 scripts/c62_contacts.py export -p /dev/ttyUSB0 contacts.csv
# or from a dump:
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v \
    --read 0x2b0000:0xa0000:c62-storage.bin
python3 scripts/c62_contacts.py export c62-storage.bin contacts.csv
```

On the radio, Menu > Contacts lists the contacts, those edited on the
radio first. Keys type a callsign prefix to search, P2 erases, Esc
clears the search. OK opens a contact card: OK edits, P2 deletes after
a confirmation, Up and Down go through the list. P1 adds a contact.
With the last call heard shown under the frequency, a long OK makes a
contact of that station; a short OK still opens the menu. The radio
keeps up to 96 contacts added, edited or deleted on top of the image,
in a journal that survives a reboot.

`build --keep-journal` writes only the image, at `0x2c4000`, and the
radio's edits stay on top of it. In the simulator, copy the image to
`contacts.bin` in `$XDG_STATE_HOME/OpenRTX/` (by default
`~/.local/state/OpenRTX/`). Run the tests with
`python3 scripts/test_c62_contacts.py`.
