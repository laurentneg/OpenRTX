# C62 apps

Apps are small programs built apart from the firmware and installed from
C62 Studio (Apps tab) or with `scripts/c62/c62_apps.py`. The radio keeps
up to **8 apps** (8 slots of 32 KiB at flash 0x1C0000). An app runs from
a 128 KiB RAM area in PSRAM (0x303A0000); only one app runs at a time.

Shipped apps:

| App        | Flags          | Keys                                                   |
|------------|----------------|--------------------------------------------------------|
| Sonde M20  | RX, serial     | Up/Down offset ±5 kHz, 4 offset 0, 6 serial 38400      |
| KISS TNC   | RX, TX, serial | 2 test frame, 3 RX only, 4 baud rate                   |
| POCSAG     | RX             | Up/Down scroll and browse, 0 delete (held: all)        |

POCSAG decodes 512, 1200 and 2400 baud at the same time (BCH 2-bit
correction), messages up to 240 characters; a codeword beyond repair
shows as '?' instead of ending the message. Only text pages are kept
(no tone-only, numeric or mostly damaged pages).

## Build

    scripts/c62/build_apps.sh          # all apps -> apps/build/*.capp
    make -C apps test                  # POCSAG host test

The script uses `arm-zephyr-eabi-gcc` if present, otherwise the
`openrtx-c62` docker image (`DOCKER="sudo -n docker"` if needed).

## Install

    python3 scripts/c62/c62_apps.py -p /dev/ttyUSB0 list
    python3 scripts/c62/c62_apps.py -p /dev/ttyUSB0 install apps/build/pocsag.capp
    python3 scripts/c62/c62_apps.py -p /dev/ttyUSB0 remove 2

The radio must be in PC link mode (Menu > Apps > PC link). No reboot is
needed: the Apps menu reloads the list.

## Writing an app

An app is one folder with C files, added to `apps/Makefile`:

```c
#include "oapp.h"

static void draw(void) { oapp_host->clear(); ... }
static int  key(uint32_t keys) { ... }

static const oapp_ops_t ops = { .size = sizeof(ops), .draw = draw,
                                .key = key, ... };

int app_init(const oapp_host_t *h) { return 0; }

OAPP_DECLARE("My app", "1.0", OAPP_F_RX, &ops);
```

Rules:

- Everything goes through `oapp_host` (`openrtx/include/apps/openrtx_app.h`):
  screen, keys, RX samples (48 kHz), TX, LEDs, serial cable. No direct
  hardware or Zephyr calls, no malloc, no C++ static constructors.
- `rx_samples` and `rx_poll` run in the RTX thread, `draw` and `key` in
  the UI thread; protect shared data with `lock()`/`unlock()`.
- Image (code + data) at most 32 KiB, image + bss at most 128 KiB.
- The ABI is versioned: the firmware refuses an app built for another
  major ABI or a newer host minor. Add fields only at the end of
  `oapp_host_t` and bump `OAPP_HOST_MINOR`.
- The `.capp` file is the raw image with an 84 byte header (magic
  `CAPP`, CRC-32); `sdk/mkcapp.py` seals it.
