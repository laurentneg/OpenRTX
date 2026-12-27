/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ROAM_H
#define ROAM_H

#include <stdbool.h>
#include <stdint.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Roaming banks: the frequencies of one trunked network (TETRA,
 * DMR...) in a bank with Roaming on (Menu > Banks, # on the
 * bank). Selecting such a bank tunes its strongest channel; a memory
 * channel of a roaming bank, with that bank or all the channels
 * selected, roams the same way: when no voice is received, the other
 * channels are read now and then, and on a weak signal or repeated
 * sync losses, and the receiver moves to one clearly stronger. Not
 * during a scan, the spectrum, nor in the menus. In dual watch each
 * VFO (A, B) roams over its own bank while the receiver is on it.
 * Decisions in core/roam_fsm.h.
 *
 * A roaming channel (core/roam_chan.h) roams over the bank it names in
 * the same way, and keeps all but the frequency.
 */

/**
 * Run the roaming, from the UI thread loop, with the state lock held,
 * after scan_task().
 *
 * @param sync_rtx: set when the radio must be reconfigured.
 */
void roam_task(bool *sync_rtx);

/** @return true while the channel heard roams (2 channels or more). */
bool roam_is_on(void);

/**
 * @param side_b: VFO B, else VFO A.
 * @return true while the channel of that VFO roams (2 channels or more).
 */
bool roam_side_is_on(bool side_b);

/**
 * Put a roaming channel on the first site of its bank, for the frequency
 * stored with it.
 *
 * @return false when its bank has no channel of its mode.
 */
bool roam_first_site(channel_t *ch);

/** @return true while the channels are being read. */
bool roam_is_probing(void);

/**
 * A digital receiver lost its sync: counts toward a check of the other
 * channels. For receivers the roaming cannot watch (RTX thread, any
 * thread).
 */
void roam_note_sync_lost(void);

#ifdef __cplusplus
}
#endif

#endif /* ROAM_H */
