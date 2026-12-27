/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ROAM_CHAN_H
#define ROAM_CHAN_H

#include <stdbool.h>
#include <stdint.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Roaming channel: a memory channel without a frequency of its own. It
 * names a bank, whose channels of the same mode are the sites of a
 * network, and roams over them (core/roam.h) even when the bank's own
 * Roaming is off. Only what makes a site is taken from the bank's
 * channel; the name, the groups listened to, the power... stay those of
 * the roaming channel, so one bank serves any number of filters.
 *
 * The bank is kept in scanList_index (slot + 1), a field no other code
 * of the C62 uses, and groupList_index marks it as such. The channel
 * also stores the frequency of its first site: an older firmware takes
 * it as a plain channel.
 */

#define ROAM_CHAN_MARK 0xB5u

/** @return true when channels of that mode can be roaming channels. */
bool roam_chan_mode(uint8_t mode);

/** @return true when ch is a roaming channel. */
bool roam_chan_is(const channel_t *ch);

/** @return the slot of the bank ch follows, SCAN_BANK_MAX when none. */
uint8_t roam_chan_slot(const channel_t *ch);

/** Follow the bank of that slot, SCAN_BANK_MAX for a plain channel. */
void roam_chan_set(channel_t *ch, uint8_t slot);

/** @return true when a channel of the bank is a site for ch. */
bool roam_chan_site(const channel_t *ch, const channel_t *site);

/** Put ch on a site: its frequencies and bandwidth, nothing else. */
void roam_chan_take(channel_t *ch, const channel_t *site);

#ifdef __cplusplus
}
#endif

#endif /* ROAM_CHAN_H */
