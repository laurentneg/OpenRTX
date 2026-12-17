/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef APP_HOST_H
#define APP_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "apps/openrtx_app.h"
#include "rtx/rtx.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The firmware side of the loadable apps (apps/openrtx_app.h): finds the
 * apps installed in the slots, loads one in the app RAM, gives it the
 * receiver (OPMODE_APP, rtx/OpMode_APP.hpp), the screen and the keys.
 */

/** An installed app, as Menu > Apps lists it. */
typedef struct {
    uint8_t slot;
    uint32_t flags;
    uint32_t size;
    char name[OAPP_NAME_LEN + 1];
    char version[OAPP_VER_LEN + 1];
} appInfo_t;

/**
 * \brief Read the slots: the valid apps, in slot order.
 *
 * @return the number of apps written to out.
 */
uint8_t app_host_scan(appInfo_t *out, uint8_t max);

/**
 * \brief Check a slot (magic, ABI, sizes, CRC).
 *
 * @return true and its description in info (may be NULL) when valid.
 */
bool app_host_check(uint8_t slot, appInfo_t *info);

/** \brief UI thread: load the app of this slot and run its init. */
bool app_host_launch(uint8_t slot);

/** \brief UI thread: stop the app (receiver, cable, LED) and unload it. */
void app_host_exit(void);

bool app_host_running(void);
uint32_t app_host_flags(void);
const char *app_host_name(void);
/** Why the last launch failed, for the screen. */
const char *app_host_error(void);

/* UI thread */
void app_host_draw(void);
void app_host_key(uint32_t keys, bool long_press);
/** The app asked for a new RX offset: true once, with the offset. */
bool app_host_takeOffset(int32_t *hz);
/** A redraw is due (asked by the app, or periodic). */
bool app_host_redrawDue(void);

/* RTX thread (OpMode_APP) */
void app_host_rxEnable(void);
void app_host_rxDisable(void);
void app_host_rxUpdate(rtxStatus_t *status);
bool app_host_busy(void);

/*
 * UI services of the table, given by the UI (ui_apps.c): screen,
 * theme, frequency and callsign.
 */
void app_ui_services(oapp_host_t *h);
void app_ui_redraw(void);

/*
 * Platform port (platform/targets/<target>/app_port_*.c).
 */

/** Read bytes of a slot (flash driver, not the cached map). */
int app_port_read(uint8_t slot, uint32_t off, void *buf, size_t len);

/** The app RAM: OAPP_RAM_BASE, OAPP_RAM_SIZE bytes. */
uint8_t *app_port_ram(void);

/** After writing code in the app RAM: write back and drop stale code. */
void app_port_sync(void *start, size_t len);

/* Programming cable */
bool app_port_serialOpen(uint32_t baud, bool rx);
void app_port_serialClose(void);
void app_port_serialBaud(uint32_t baud);
size_t app_port_serialRead(uint16_t *buf, size_t cap);
void app_port_serialWrite(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* APP_HOST_H */
