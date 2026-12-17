/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPENRTX_APP_H
#define OPENRTX_APP_H

/*
 * Loadable apps (Menu > Apps): programs built apart from the firmware
 * (apps/ in the source tree) and installed on their own in an app slot
 * of the radio, from C62 Studio or scripts/c62/c62_apps.py.
 *
 * This header is the whole contract between the firmware (the host) and
 * an app; both include it. Rules for changing it:
 *  - OAPP_ABI changes only when an existing field moves or changes
 *    meaning. The host refuses apps of another ABI.
 *  - New host services go at the end of oapp_host_t and bump
 *    OAPP_HOST_MINOR; an app that needs them sets min_host_minor.
 *  - New app callbacks go at the end of oapp_ops_t; the host reads
 *    ops->size before calling one.
 *
 * One app runs at a time. The host copies its image from the flash slot
 * to the app RAM and runs it there, so every app is linked for the same
 * address (OAPP_RAM_BASE) and any app fits any slot.
 *
 * Threads: init, exit, draw and key run on the UI thread; rx_* and busy
 * on the RTX thread. Data shared between the two is guarded with
 * host->lock() / host->unlock(). Nothing may block for long: the UI
 * thread runs at 40 Hz, the RTX thread gets a 10 ms block every 10 ms.
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OAPP_MAGIC 0x50504143u /* "CAPP" */
#define OAPP_ABI 1u
#define OAPP_HOST_MINOR 0u

/* C62 layout: slots at the end of the DSP partition, RAM in PSRAM. */
#define OAPP_AREA_OFFSET 0x1C0000u /* flash offset of the app area     */
#define OAPP_SLOT_SIZE 0x8000u     /* 32 KiB, the largest image         */
#define OAPP_SLOTS 8u              /* apps installed at most            */
#define OAPP_AREA_SIZE (OAPP_SLOT_SIZE * OAPP_SLOTS)
#define OAPP_RAM_BASE 0x303A0000u
#define OAPP_RAM_SIZE 0x20000u /* 128 KiB: image, data and bss      */

#define OAPP_NAME_LEN 16
#define OAPP_VER_LEN 12

/* oapp_header_t.flags */
#define OAPP_F_RX (1u << 0)     /* takes the receiver (flat 48 kHz)   */
#define OAPP_F_TX (1u << 1)     /* may key the transmitter (host->tx) */
#define OAPP_F_SERIAL (1u << 2) /* uses the programming cable         */

/* Samples given to rx_samples and asked from a tx fill: 48 kHz. */
#define OAPP_RATE 48000u

/* Keys, as in the firmware's keyboard.h. */
#define OAPP_KEY_0 (1u << 0)
#define OAPP_KEY_1 (1u << 1)
#define OAPP_KEY_2 (1u << 2)
#define OAPP_KEY_3 (1u << 3)
#define OAPP_KEY_4 (1u << 4)
#define OAPP_KEY_5 (1u << 5)
#define OAPP_KEY_6 (1u << 6)
#define OAPP_KEY_7 (1u << 7)
#define OAPP_KEY_8 (1u << 8)
#define OAPP_KEY_9 (1u << 9)
#define OAPP_KEY_STAR (1u << 10)
#define OAPP_KEY_HASH (1u << 11)
#define OAPP_KEY_ENTER (1u << 12)
#define OAPP_KEY_ESC (1u << 13) /* always leaves the app (host) */
#define OAPP_KEY_UP (1u << 14)
#define OAPP_KEY_DOWN (1u << 15)
#define OAPP_KEY_LEFT (1u << 16)
#define OAPP_KEY_RIGHT (1u << 17)
#define OAPP_KNOB_LEFT (1u << 27)
#define OAPP_KNOB_RIGHT (1u << 28)

/* Fonts and text alignment. */
enum {
    OAPP_FONT_5PT = 0,
    OAPP_FONT_6PT,
    OAPP_FONT_8PT,
    OAPP_FONT_9PT,
    OAPP_FONT_10PT,
    OAPP_FONT_12PT,
    OAPP_FONT_16PT,
};

enum { OAPP_LEFT = 0, OAPP_CENTER, OAPP_RIGHT };

/* Colours: 0xRRGGBB, or one of the theme's (host->theme). */
enum {
    OAPP_THEME_TEXT = 0, /* main text          */
    OAPP_THEME_SOFT,     /* secondary text     */
    OAPP_THEME_DIM,      /* hints, key legends */
    OAPP_THEME_DIVIDER,  /* lines              */
    OAPP_THEME_GOOD,     /* green              */
    OAPP_THEME_WARN,     /* orange             */
    OAPP_THEME_BAD,      /* red                */
    OAPP_THEME_ACCENT,   /* cyan               */
};

/* LEDs */
enum { OAPP_LED_GREEN = 0, OAPP_LED_RED };

/**
 * Fills a transmit buffer at OAPP_RATE.
 *
 * @return the samples written; fewer than n ends the burst after them.
 */
typedef size_t (*oapp_tx_fill_t)(int16_t *buf, size_t n, void *ctx);

/** Services of the firmware, given to init(). */
typedef struct oapp_host {
    uint16_t abi;   /* OAPP_ABI                         */
    uint16_t minor; /* OAPP_HOST_MINOR of the firmware  */
    uint32_t size;  /* sizeof(oapp_host_t)              */

    /* System */
    uint32_t (*ticks_ms)(void);
    void (*sleep_ms)(uint32_t ms);
    int (*vsnprintf)(char *buf, size_t len, const char *fmt, va_list ap);
    void *(*memcpy)(void *d, const void *s, size_t n);
    void *(*memset)(void *d, int c, size_t n);
    void *(*memmove)(void *d, const void *s, size_t n);
    int (*rand)(void);
    void (*lock)(void); /* one mutex for the app, UI and RTX threads */
    void (*unlock)(void);
    void (*log)(const char *text); /* console line (muted with serial) */

    /* Screen (UI thread, from draw only) */
    int16_t screen_w;
    int16_t screen_h;
    void (*clear)(void);
    void (*text)(int16_t x, int16_t baseline, uint8_t font, uint8_t align,
                 uint32_t rgb, const char *s);
    void (*fill)(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t rgb);
    uint8_t (*font_height)(uint8_t font);
    uint8_t (*font_ascent)(uint8_t font);
    uint32_t (*theme)(uint8_t which);
    /** Title bar as the firmware's screens; returns the first free row. */
    int16_t (*title)(const char *title, const char *tag, uint32_t tag_rgb);
    /** Ask for a redraw now (otherwise a few times a second). */
    void (*redraw)(void);

    /* Radio */
    uint32_t (*rx_freq)(void);         /* Hz, channel plus offset */
    int32_t (*rx_offset)(void);
    void (*set_rx_offset)(int32_t hz); /* UI thread, +/- 1 MHz at most */
    int16_t (*rssi)(void);             /* dBm */
    const char *(*callsign)(void);     /* settings callsign, may be "" */
    void (*led)(uint8_t led, bool on);
    /**
     * Transmit a burst (OAPP_F_TX apps, RTX thread, from rx_poll only):
     * the receiver stops, fill() is called until it returns less than
     * asked, then the receiver starts again.
     *
     * @return false if not allowed here (RX only channel, band, TX off).
     */
    bool (*tx)(oapp_tx_fill_t fill, void *ctx);
    bool (*tx_allowed)(void);

    /* Programming cable (OAPP_F_SERIAL apps, any thread) */
    /** Take the cable; rx also turns the PTT pad into the UART input. */
    bool (*serial_open)(uint32_t baud, bool rx);
    void (*serial_close)(void);
    void (*serial_baud)(uint32_t baud);
    /** Bytes received; bit 8 set marks a line error. */
    size_t (*serial_read)(uint16_t *buf, size_t cap);
    void (*serial_write)(const uint8_t *buf, size_t len);
} oapp_host_t;

/** What an app does; any callback may be NULL. */
typedef struct oapp_ops {
    uint32_t size; /* sizeof(oapp_ops_t) of the app's build */

    /** UI thread, at launch, after the image is in RAM. 0 = run. */
    int (*init)(const oapp_host_t *host);
    /** UI thread, when leaving (receiver already given back). */
    void (*exit)(void);

    /* RTX thread */
    void (*rx_start)(void);
    void (*rx_stop)(void);
    /** Flat discriminator at OAPP_RATE, blocks of 10 ms. */
    void (*rx_samples)(const int16_t *s, size_t n);
    /** After each block, or every 10 ms without one. */
    void (*rx_poll)(void);
    /** Something heard: green LED and "busy" for the firmware. */
    bool (*busy)(void);

    /* UI thread */
    void (*draw)(void);
    /** A key (Esc is the host's). */
    void (*key)(uint32_t keys, bool long_press);
} oapp_ops_t;

/** At offset 0 of an image. */
typedef struct oapp_header {
    uint32_t magic;      /* OAPP_MAGIC                                */
    uint16_t abi;        /* OAPP_ABI                                  */
    uint16_t hdr_size;   /* sizeof(oapp_header_t)                     */
    uint32_t image_size; /* bytes copied to RAM, header included      */
    uint32_t crc32;      /* CRC-32 (zlib) of the image, this field 0  */
    uint32_t load_addr;  /* OAPP_RAM_BASE                             */
    uint32_t bss_start;  /* zeroed before init                        */
    uint32_t bss_end;    /* end of the app's RAM, <= base + RAM size  */
    uint32_t flags;      /* OAPP_F_*                                  */
    uint16_t min_host_minor;
    uint16_t reserved0;
    const oapp_ops_t *ops;
    char name[OAPP_NAME_LEN];   /* menu name, NUL padded */
    char version[OAPP_VER_LEN]; /* "1.0", NUL padded     */
    uint32_t reserved[4];
} oapp_header_t;

#define OAPP_HDR_CRC_OFFSET 12u

#ifdef __cplusplus
}
#endif

#endif /* OPENRTX_APP_H */
