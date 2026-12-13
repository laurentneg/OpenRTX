/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_APPS_H
#define UI_APPS_H

#include <stdint.h>

/*
 * Menu > Apps: programs that take the receiver for themselves while
 * their screen is open (state.app_opmode), as the overlay apps of the
 * UV-K1/K5 v3 firmware do. ui.c handles the keys.
 */

/** Entries of Menu > Apps. */
enum appItems {
#ifdef CONFIG_SONDE
    APP_ITEM_SONDE,
#endif
#ifdef CONFIG_KISS_TNC
    APP_ITEM_KISS,
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
    APP_ITEM_CODEPLUG,
#endif
    APP_ITEM_COUNT
};

/** Name of an Apps entry, for the menu list. */
int ui_appsEntryName(char *buf, uint8_t max_len, uint8_t index);

#ifdef CONFIG_SONDE
/** The Sonde M20 screen. */
void ui_drawSonde(void);
#endif

#ifdef CONFIG_KISS_TNC
/** The KISS TNC screen. */
void ui_drawKiss(void);
#endif

#ifdef CONFIG_C62_CODEPLUG_LINK
/** Live CHIRP / codeplug cable link. */
void ui_drawCodeplug(void);
#endif

#endif /* UI_APPS_H */
