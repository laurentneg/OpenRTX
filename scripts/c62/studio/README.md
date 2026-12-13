# C62 Studio

Web page to edit the codeplug of a Retevis C62 running OpenRTX, in the
spirit of CHIRP: channels, radio and digital settings, DMR contacts and
RX lists, TETRA groups and lists, identities, banks and scan ranges.

It talks to the radio over the programming cable with Web Serial (Chrome,
Edge or Opera on a computer) and the OCPL PC link, the same protocol as
`scripts/c62_codeplug.py` and the CHIRP driver. Nothing leaves the
computer: the page runs entirely in the browser.

## Run

Open `index.html` in Chrome, or serve the folder:

    python3 -m http.server 8000 -d scripts/c62/studio

then open http://localhost:8000. Any static host over HTTPS works too.

## Use

- **Lire le poste**: radio on, cable plugged in. The page wakes the PC
  link by itself and reads the 64 KiB codeplug area.
- **Écrire dans le poste**: writes it back; the radio reboots.
- **Ouvrir / Enregistrer .bin**: storage partition image (to flash at
  0x2B0000 only), a PC link read, or a full 4 MiB backup.
- **Exporter / Importer CSV**: the columns of `scripts/c62_chirp.py`.

## Tests

    node scripts/c62/studio/test_core.js [dump.bin]
    python3 scripts/c62/studio/test_studio.py dump.bin

The second one checks the page's sealed image byte for byte against the
Python tools, and that they read the page's edits back.
