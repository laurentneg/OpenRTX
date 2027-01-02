# C62 Studio

Web page to edit the codeplug of a Retevis C62 running OpenRTX, in the
spirit of CHIRP: channels, radio and digital settings, DMR contacts and
RX lists, TETRA groups and lists, identities, banks and scan ranges.

It talks to the radio over the programming cable with Web Serial (Chrome,
Edge or Opera on a computer) and the OCPL PC link, the same protocol as
`scripts/c62_codeplug.py` and the CHIRP driver. Nothing leaves the
computer: the page runs entirely in the browser.

## Run

The page is online at <https://laurentneg.github.io/OpenRTX/>, published
from the `c62_full_modes` branch by the "C62 Studio on GitHub Pages"
workflow (`.github/workflows/c62-studio-pages.yml`; the repository's
Settings > Pages > Source must be "GitHub Actions").

Locally, open `index.html` in Chrome, or serve the folder:

    python3 -m http.server 8000 -d scripts/c62/studio

then open http://localhost:8000. Any static host over HTTPS works too.

## Use

- **Lire le poste**: radio on, cable plugged in. The page wakes the PC
  link by itself and reads the 64 KiB codeplug area, then the 160 KiB
  channel area (512 memory channels) when the firmware has one (the
  OCPL hello gives its offset and size).
- **Écrire dans le poste**: writes both back; the radio reboots. Channels
  1-64 are also copied to the storage image, so an older firmware (64
  channels, no channel area) still finds them.
- **Ouvrir / Enregistrer .bin**: storage partition image (to flash at
  0x2B0000 only), a PC link read, or a full 4 MiB backup.
- **Canaux** tab: type another number in the # column to move a channel,
  or drag it by its handle (⠿); "+ Nouveau au n°…" creates one at a
  chosen number. Nothing is overwritten: when the number is taken, the
  channels in the way shift by one up to the first free slot (typing
  a number asks first, and can swap the two instead). Identity, Skip,
  banks and the channels the VFOs were left on follow.
  **Duplex**: simplex, + or − with an offset, or TX to type the transmit
  frequency itself. A split wider than 20 MHz is shown as TX.
- **Roaming sur la banque** and **Un seul GSSI** of a TETRA channel: the
  bank it follows, and the one group it listens to.
- **Réglages** tab: the settings of the radio's menus, its long press
  shortcuts included. The callsign and the DMR ID are in the Identités
  tab; the radio's own ones, from before the identities, show only for a
  codeplug without any.
- **Exporter / Importer CSV**: the columns of `scripts/c62_chirp.py`.
- **Firmware** tab: flashes `zephyr.bin` at 0x0 and `dsp_firmware.bin`
  at 0x100000 over the cskburn serial protocol (`csk.js`), radio in burn
  mode. It checks the headers and SHA256SUMS, offers a verified 4 MiB
  backup first, asks for confirmation, then checks each image by MD5 on
  the radio. Nothing at or above 0x2B0000 can be written (`checkWrite`).
  `burner.js` embeds cskburn's CSK6 RAM loader (Apache-2.0, see NOTICE).
  The DSP image is limited to 768 KiB (0x100000-0x1BFFFF).
- **Apps** tab: lists the 8 app slots (flash 0x1C0000, 32 KiB each) over
  the PC link, installs `.capp` files built by `scripts/c62/build_apps.sh`
  (CRC checked after writing) and erases slots. No reboot needed. See
  `apps/README.md`.

## Tests

    node scripts/c62/studio/test_core.js [dump.bin]
    python3 scripts/c62/studio/test_studio.py dump.bin
    node scripts/c62/studio/test_csk.js [firmware_dir]

The second one checks the page's sealed image byte for byte against the
Python tools, and that they read the page's edits back.
