/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CHANNELS_C62_H
#define CHANNELS_C62_H

#include <stdbool.h>
#include <stdint.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Memory channels of the C62 (c62_chan_area.h), cached in PSRAM. A change
 * is written to flash a second after it, when nvm_poll() finds the radio
 * quiet, or at once by c62_channels_flush().
 */

/** @return 0 and the channel, -1 if pos is empty or out of range. */
int c62_channels_read(uint16_t pos, channel_t *ch);

/** @return 0, -1 if pos is out of range. */
int c62_channels_write(uint16_t pos, const channel_t *ch);

/** @return 0, -1 if pos is out of range. */
int c62_channels_delete(uint16_t pos);

bool c62_channels_used(uint16_t pos);

/** Channels in use. */
uint16_t c62_channels_count(void);

/** Every channel deleted. */
void c62_channels_clear(void);

/** Write the changes a second old or more. */
void c62_channels_poll(void);

/** Write the changes now. */
void c62_channels_flush(void);

#ifdef __cplusplus
}
#endif

#endif /* CHANNELS_C62_H */
