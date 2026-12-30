# OpenRTX for the Retevis C62

Multi-mode firmware for the Retevis C62 handheld, built on
[OpenRTX](https://openrtx.org), the modular open source firmware for
amateur radio. This branch, `c62_full_modes`, gathers all the C62 work:
every operating mode, the new user interface, the PC tools and the
C62 Studio web page.

> **Experimental firmware.** Back up your radio's own 4 MiB flash before
> the first flash and keep it: a C62 can only be restored from its own
> backup. See the disclaimer at the end.

## Modes

| Mode | RX | TX | Status |
|---|---|---|---|
| FM (wide / narrow), 1750 Hz tone | yes | yes | Working |
| AM (airband) | yes | no | Validated |
| USB / LSB | yes | no | Validated |
| D-STAR | yes | yes | Working (MMDVM hotspot) |
| NXDN 6.25 kHz and 12.5 kHz | yes | yes | Validated |
| C4FM / YSF (DN and VW) | yes | yes | Working |
| DMR Tier I/II direct, repeater RX | yes | yes | Open |
| P25 Phase 1 (conventional, trunking follow) | yes | yes | RX working, TX to be confirmed |
| dPMR | yes | yes | Untested |
| M17 | yes | yes | Working |
| TETRA (TMO and DMO, clear speech) | yes | no | Working |
| Auto (D-STAR, NXDN, C4FM, DMR, P25, M17 detect) | yes | in the detected mode | Validated |

Status details, per mode, are in the [user guide](docs/c62-user-guide.md).

## Features

- Interface: compact header with S-meter, one colour per mode, dual watch
  (Disp / Recv), caller card and last heard line, quick menu (MONI + key),
  keypad entry of every ID, talkgroup and code.
- Contacts database (up to 9,308 entries, with edits on the radio) and
  up to 8 named identities (callsign, DMR ID, NXDN, dPMR, TETRA ISSI).
- 512 channels in up to 32 banks, a bank for each VFO. TETRA roaming
  channels: they follow the sites of a bank and keep their own groups.
- FM with CTCSS or DCS, set apart for RX and TX; 25, 12.5 and 6.25 kHz.
- Reverse and mono (TX on the RX frequency), 8.33 kHz airband step, and
  shortcuts to choose for a long press on the digit keys.
- Scan of VFO ranges and memory banks, with Skip scan; spectrum analyser
  (long press on 5) with waterfall and a squelch bar that stops on a signal.
- Close Call: finds a strong transmitter near by, without its frequency.
- Transmit frequency correction and microphone gains (FM and digital).
- Apps installed apart from the firmware: Meteomodem M20 radiosonde
  receiver, 1200 baud KISS TNC (APRS), POCSAG pager. PC link for CHIRP and
  C62 Studio.

## Documentation

| Document | Content |
|---|---|
| [docs/c62-user-guide.md](docs/c62-user-guide.md) | User guide: keys, screens, each mode, contacts, identities, scan, apps, console |
| [scripts/c62/README.md](scripts/c62/README.md) | Build with Docker, build options, flash with cskburn, RX baseband capture |
| [platform/targets/c62/README.md](platform/targets/c62/README.md) | Target notes: DSP firmware, simulator, flash layout, CHIRP and CSV tools, identities, contacts |
| [scripts/c62/studio/README.md](scripts/c62/studio/README.md) | C62 Studio: codeplug editor and firmware flasher in the browser |
| [SUIVI.md](SUIVI.md) | Work log, in French: every change and on-air test |
| [AGENTS.md](AGENTS.md), [docs/claude-skills](docs/claude-skills) | Notes for contributors and coding agents |

## Quick start

**Build the firmware.** There is no prebuilt release: the digital voice
modes need AMBE/IMBE vocoders, which cannot be shipped in a distributed
firmware. Build it yourself, with Docker only:

```bash
mkdir c62-ws && cd c62-ws
git clone -b c62_full_modes https://github.com/laurentneg/OpenRTX.git
docker build -t openrtx-c62 OpenRTX/scripts/c62
docker run --rm -it --user "$(id -u):$(id -g)" -v "$PWD":/work \
    openrtx-c62 c62-build -DC62_MBE=ON
```

No separate download is needed: with `-DC62_MBE=ON`, CMake fetches the
vocoder itself while configuring, from
<https://github.com/srcejon/mbevocoder/archive/refs/heads/main.tar.gz>
(the `C62_MBE_URL` default), and turns on D-STAR, NXDN, dPMR, DMR, P25
and Auto. To use a copy you downloaded yourself (offline build, pinned
version), extract it and pass its folder instead:

```bash
curl -L -o mbevocoder.tar.gz \
    https://github.com/srcejon/mbevocoder/archive/refs/heads/main.tar.gz
tar xzf mbevocoder.tar.gz -C OpenRTX     # gives OpenRTX/mbevocoder-main
docker run --rm -it --user "$(id -u):$(id -g)" -v "$PWD":/work \
    openrtx-c62 c62-build -DC62_MBE=ON -DC62_MBE_DIR=mbevocoder-main
```
 Without it the firmware has FM,
AM, USB/LSB, C4FM, M17 and TETRA. A firmware built with the vocoder is
for your own radio only: do not publish it. Details and offline options:
[scripts/c62/README.md](scripts/c62/README.md#all-modes-build-with-the-vocoder).
The images are `OpenRTX/build_c62/zephyr/zephyr.bin` and
`dsp_firmware.bin`.

**Flash** with [cskburn](https://github.com/LISTENAI/cskburn/releases) over
the Kenwood programming cable, radio in burn mode (off, hold the lower side
key, power on, release; the screen stays dark; enter burn mode again before
each command):

```bash
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v --read 0x0:0x400000:backup.bin
cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v --verify-all \
    0x100000 dsp_firmware.bin 0x000000 zephyr.bin
```

C62 Studio can do both steps from the browser.

**Program channels** with one of:

- [C62 Studio](https://laurentneg.github.io/OpenRTX/), in Chrome or Edge
  (Web Serial): channels, settings, DMR contacts and RX lists, TETRA,
  identities, banks, scan ranges, contacts database, CSV, firmware.
  Nothing leaves your computer.
- CHIRP with the `scripts/chirp_c62_openrtx.py` module (radio in Menu >
  Apps > PC link).
- The command line tools `scripts/c62_codeplug.py`, `c62_chirp.py` (CSV)
  and `c62_contacts.py` (contacts database).

**Try it without a radio**: the Linux simulator shows the C62 screen and
menus.

```bash
meson setup build_linux
meson compile -C build_linux openrtx_linux_c62
./build_linux/openrtx_linux_c62
```

## Upstream OpenRTX

OpenRTX also runs on the TYT MD-3x0 / MD-UV3x0 / MD-9600, Radioddity
GD-77, Baofeng DM-1801 / DM-1701, Module17 and CS7000. For those radios,
the M17 mode and the official releases, see [openrtx.org](https://openrtx.org)
and [github.com/OpenRTX/OpenRTX](https://github.com/OpenRTX/OpenRTX).

## Disclaimer

This project was created for research and amateur radio use only, we are not
responsible for improper use of this code which might lead to unauthorized
transmission, reception or any patent infringments.

The OpenRTX firmware is released WITHOUT ANY WARRANTY: Anyone flashing a binary
image obtained from the sources made available through this repository does so at
their own risk. We always test all the code on our devices before publishing it
on the repository, however we cannot guarantee the absolute absence of bugs nor of
potential side effects.

## Contact

To reach out, visit our [M17 Reflector](https://m17.openrtx.org) or join our Matrix room for general discussion [#openrtx_general:matrix.org
](https://matrix.to/#/#openrtx_general:matrix.org) or the Matrix space [#openrtx:matrix.org](https://matrix.to/#/#openrtx:matrix.org) which contains many additional rooms or our [Discord Server](https://discord.gg/TbR2FVtMya).

## Donate

To support the development of OpenRTX you can donate using [Liberapay](https://liberapay.com/OpenRTX/donate). \
If you want to donate hardware to facilitate porting and development of OpenRTX, please [contact us](https://github.com/OpenRTX/OpenRTX#contact).

## License

This software is released under the GNU GPL v3.

minmea is released under the DO WHAT THE FUCK YOU WANT TO PUBLIC LICENSE v2.

[QRCode](https://github.com/ricmoo/QRCode) is released under the MIT License.

Code for STM32F405 USB driver is released under the MCD-ST Liberty SW License Agreement V2.

uf2conf.py and related files are released by Microsoft Corporation under MIT license.

## Credits

OpenRTX is being made by:

- Niccolò Izzo IU2KIN <n@izzo.sh>
- Silvano Seva IU2KWO <silseva@fastwebnet.it>
- Federico Amedeo Izzo IU2NUO <federico@izzo.pro>
- Frederik Saraci IU2NRO <frederik.saraci@gmail.com>

Our wholehearted thanks go to the following contributors from the community:

- Joseph Stephen VK7JS, who implemented voice prompts

All this is possible by the huge reverse engineering effort of Travis Goodspeed and all the contributors of the [md380tools](https://github.com/travisgoodspeed/md380tools).

A huge thanks goes to Roger Clark, and his [OpenGD77](https://github.com/rogerclarkmelbourne/OpenGD77) (repo no longer available) which not only inspired this project, but as a precursor, provided a working code example for the GD77 radio family.

A warm thank you goes to Wojciech Kaczmarski SP5WWP and the [M17](https://m17project.org) community for bringing their libre protocol into our obscure undocumented hardware.

Also, a thank you for donating hardware to this project goes to:
* M17 Project
* laurivosandi
* smeegle5000

And thanks to everyone who donated via [LiberaPay](https://liberapay.com/OpenRTX/donate).

## Translation

Contribute to the crowdsourced effort to make OpenRTX more accessible by helping [translate it](https://hosted.weblate.org/projects/openrtx/). Weblate proudly supports libre projects like OpenRTX with their tools to help this.

[![Translation status](https://hosted.weblate.org/widget/openrtx/287x66-grey.png)](https://hosted.weblate.org/engage/openrtx/)
