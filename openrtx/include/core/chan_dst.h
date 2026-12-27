/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CHAN_DST_H
#define CHAN_DST_H

#include <stdbool.h>
#include <stdint.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * DMR (talkgroup or private ID), P25 (talkgroup) and dPMR (called ID)
 * send to the address in channel_t.dpmr_called. A VFO keeps its fields
 * when its mode changes, so a talkgroup set in DMR came back as the P25
 * talkgroup, and so on. Each of these modes now keeps its own value in
 * channel_t.mode_dst: dpmr_called stays the value of the mode in use,
 * which the RTX and the editors read as before, and it is swapped when
 * the mode changes.
 *
 * A mode without such a destination (FM, NXDN, D-STAR...) leaves
 * dpmr_called as it is.
 */

#define CHAN_DST_MAGIC   0xD5u
#define CHAN_DST_DEFAULT 1u    /* as cps_getDefaultChannel() */

/**
 * @return true when the mode keeps its destination in dpmr_called and
 * in channel_t.mode_dst.
 */
bool chan_dst_hasSlot(uint8_t mode);

/**
 * \brief Set up mode_dst in a channel saved before it existed. Call it
 * before the mode of the channel changes.
 *
 * The value in dpmr_called is taken as the one of the current mode;
 * the other modes get CHAN_DST_DEFAULT. When the current mode has no
 * destination, nobody knows whose it is: every mode gets it.
 * A channel already set up is left as it is.
 *
 * @param ch: the channel.
 */
void chan_dst_prepare(channel_t *ch);

/**
 * \brief After the mode of a channel changed: the destination of the
 * mode left is kept, the one of the new mode goes to dpmr_called.
 * Nothing happens while the mode did not change.
 *
 * @param ch: the channel, its new mode already set.
 */
void chan_dst_follow(channel_t *ch);

/**
 * \brief Change the mode of a channel, its destinations following.
 *
 * @param ch: the channel.
 * @param mode: the new mode.
 */
void chan_dst_setMode(channel_t *ch, uint8_t mode);

/**
 * @return the destination a mode of the channel sends to: dpmr_called
 * for the mode in use, else the value kept for that mode.
 */
uint32_t chan_dst_get(const channel_t *ch, uint8_t mode);

/**
 * @return the one TETRA group (GSSI) the channel listens to, 0 when it
 * uses its list or listens to all.
 */
uint32_t chan_dst_tetraGssi(const channel_t *ch);

/** Listen to that TETRA group alone, 0 to use the list again. */
void chan_dst_setTetraGssi(channel_t *ch, uint32_t gssi);

#ifdef __cplusplus
}
#endif

#endif /* CHAN_DST_H */
