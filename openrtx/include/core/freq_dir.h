/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FREQ_DIR_H
#define FREQ_DIR_H

#include <stdbool.h>
#include <stdint.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Temporary use of a channel whose TX and RX frequencies differ, every
 * mode (Settings > Radio, or a long-press key):
 *   reverse: receive on the TX frequency, transmit on the RX one;
 *   mono: receive and transmit on the RX frequency.
 *
 * Nothing is saved and the channel itself is never changed: the change
 * is made on the copy that configures the radio and on the one drawn.
 * Each VFO (A, B) has its own, tied to the channel it was set on: once
 * that VFO is on another channel or frequency, by hand, by a scan or by
 * roaming, it is over. Used from the UI thread.
 */
typedef enum
{
    FREQ_DIR_NORMAL = 0,
    FREQ_DIR_REVERSE,
    FREQ_DIR_MONO
}
freqDir_t;

/** Memory index given for a VFO that is not on a memory channel. */
#define FREQ_DIR_VFO (-1)

/**
 * Set the use of the channel of a VFO; it replaces the one before.
 *
 * @param side_b: VFO B, else VFO A.
 * @param dir: what to do.
 * @param ch: the channel of that VFO.
 * @param mem: its memory index, FREQ_DIR_VFO on a frequency.
 * @return false when TX and RX are the same: nothing to change, normal.
 */
bool freq_dir_set(bool side_b, freqDir_t dir, const channel_t *ch, int mem);

/** @return what is set on a VFO. */
freqDir_t freq_dir_get(bool side_b);

/**
 * Tell which channel a VFO is on: another one than the setting was made
 * on ends it.
 *
 * @return true when it has just ended.
 */
bool freq_dir_track(bool side_b, const channel_t *ch, int mem);

/**
 * Change the frequencies of a copy of the channel of a VFO as set. In
 * reverse the FM tones are swapped with the frequencies. A copy that is
 * not of the channel it was set on is left as it is.
 */
void freq_dir_apply(bool side_b, channel_t *ch, int mem);

#ifdef __cplusplus
}
#endif

#endif /* FREQ_DIR_H */
