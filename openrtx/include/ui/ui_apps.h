/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_APPS_H
#define UI_APPS_H

#include <stdint.h>

/*
 * Menu > Apps: the loadable apps installed on the radio (core/app_host.h),
 * then PC link. An app takes the receiver for itself while its screen is
 * open (state.app_opmode), as the overlay apps of the UV-K1/K5 v3
 * firmware do. ui.c handles the keys.
 */

/** ui_appsSlot() of the PC link entry. */
#define UI_APPS_PC_LINK (-2)

/** Read the installed apps again (entering the menu, after an exit). */
void ui_appsRefresh(void);

/** Entries of Menu > Apps. */
uint8_t ui_appsCount(void);

/** Slot of an entry, UI_APPS_PC_LINK, or -1 for none. */
int ui_appsSlot(uint8_t index);

/** Name of an Apps entry, for the menu list. */
int ui_appsEntryName(char *buf, uint8_t max_len, uint16_t index);

#ifdef CONFIG_APPS
/** The screen of the running app. */
void ui_drawAppRun(void);
#endif

#ifdef CONFIG_C62_CODEPLUG_LINK
/** Live CHIRP / codeplug cable link. */
void ui_drawCodeplug(void);
#endif

#endif /* UI_APPS_H */
