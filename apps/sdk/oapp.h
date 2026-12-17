/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OAPP_H
#define OAPP_H

/*
 * Helpers for writing a loadable app (apps/README.md). The contract with
 * the firmware is openrtx/include/apps/openrtx_app.h.
 *
 * An app defines app_init(), its oapp_ops_t with .init = oapp_sdk_init,
 * and declares itself once:
 *
 *     static const oapp_ops_t ops = { .size = sizeof(oapp_ops_t),
 *                                     .init = oapp_sdk_init, ... };
 *     OAPP_DECLARE("POCSAG", "1.0", OAPP_F_RX, &ops);
 *
 * oapp_sdk_init sets oapp_host (the firmware's services, used by the
 * SDK's snprintf and rand) and then calls app_init().
 */

#include "apps/openrtx_app.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The firmware's services, set before init() runs. */
extern const oapp_host_t *oapp_host;

/* Linker symbols (apps/sdk/app.ld). */
extern char __oapp_image_size[];
extern char __oapp_bss_start[];
extern char __oapp_bss_end[];

/* The SDK's init: sets oapp_host, then calls app_init(). */
int oapp_sdk_init(const oapp_host_t *host);
/** The app's own init, 0 to run. */
int app_init(const oapp_host_t *host);

#define OAPP_DECLARE(NAME, VERSION, FLAGS, OPS)               \
    __attribute__((section(".oapp_header"), used))            \
    const oapp_header_t oapp_header = {                       \
        .magic = OAPP_MAGIC,                                  \
        .abi = OAPP_ABI,                                      \
        .hdr_size = sizeof(oapp_header_t),                    \
        .image_size = (uint32_t)(uintptr_t)__oapp_image_size, \
        .crc32 = 0,                                           \
        .load_addr = OAPP_RAM_BASE,                           \
        .bss_start = (uint32_t)(uintptr_t)__oapp_bss_start,   \
        .bss_end = (uint32_t)(uintptr_t)__oapp_bss_end,       \
        .flags = (FLAGS),                                     \
        .min_host_minor = 0,                                  \
        .ops = (OPS),                                         \
        .name = NAME,                                         \
        .version = VERSION,                                   \
    }

/* The libc an app has: snprintf through the firmware, the rest here. */
int snprintf(char *buf, size_t len, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
int vsnprintf(char *buf, size_t len, const char *fmt, va_list ap);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int rand(void);
int abs(int v);

/* Colours of the theme, as 0xRRGGBB. */
static inline uint32_t oapp_theme(uint8_t which)
{
    return oapp_host->theme(which);
}

#ifdef __cplusplus
}
#endif

#endif /* OAPP_H */
