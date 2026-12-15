/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CHAN_PLANS_H
#define CHAN_PLANS_H

#include <stdbool.h>
#include <stdint.h>
#include "core/datatypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Channel plans: bands used by channel number rather than by frequency.
 * A VFO put in a plan tunes its channels, receive only.
 */
enum chanPlan {
    CHPLAN_OFF = 0,
    CHPLAN_MARINE, /**< International maritime VHF, coast side         */
    CHPLAN_PMR446, /**< PMR446, 16 channels                            */
    CHPLAN_CB,     /**< CB, CEPT 40 channels (27 MHz, extended RX)     */
    CHPLAN_NUM
};

/**
 * \brief Name of a plan.
 * @param plan: a chanPlan.
 * @return its name, "Off" for CHPLAN_OFF.
 */
const char *chanPlan_name(uint8_t plan);

/**
 * \brief Receive frequency of a channel.
 * @param plan: a chanPlan.
 * @param chan: channel number.
 * @return the frequency, 0 when the plan has no such channel.
 */
freq_t chanPlan_freq(uint8_t plan, uint16_t chan);

/**
 * \brief First channel of a plan.
 * @param plan: a chanPlan.
 * @return its lowest channel number, 0 for CHPLAN_OFF.
 */
uint16_t chanPlan_first(uint8_t plan);

/**
 * \brief Next existing channel up or down, wrapping round.
 * @param plan: a chanPlan.
 * @param chan: channel number.
 * @param dir: channels to move, negative down.
 * @return the channel number.
 */
uint16_t chanPlan_step(uint8_t plan, uint16_t chan, int dir);

/**
 * \brief Channel of a frequency.
 * @param plan: a chanPlan.
 * @param freq: frequency.
 * @param chan: the channel, when found.
 * @return true when freq is a channel of the plan.
 */
bool chanPlan_fromFreq(uint8_t plan, freq_t freq, uint16_t *chan);

/**
 * \brief Number of existing channels of a plan, the list a scan goes
 * through.
 * @param plan: a chanPlan.
 * @return how many channels, 0 for CHPLAN_OFF.
 */
uint16_t chanPlan_count(uint8_t plan);

/**
 * \brief Channel at a position of the plan's list, in channel order.
 * @param plan: a chanPlan.
 * @param idx: position, from 0 to chanPlan_count() - 1.
 * @return the channel number, 0 past the end.
 */
uint16_t chanPlan_at(uint8_t plan, uint16_t idx);

/**
 * \brief Position of a channel in the plan's list.
 * @param plan: a chanPlan.
 * @param chan: channel number.
 * @param idx: its position, when found.
 * @return true when chan is a channel of the plan.
 */
bool chanPlan_index(uint8_t plan, uint16_t chan, uint16_t *idx);

/**
 * \brief FM bandwidth of a plan's channels.
 * @param plan: a chanPlan.
 * @return 0 for 12.5 kHz, 1 for 25 kHz (BW_12_5, BW_25).
 */
uint8_t chanPlan_bandwidth(uint8_t plan);

/**
 * \brief Whether a plan needs extended RX on the C62.
 * @param plan: a chanPlan.
 * @return true for CB (27 MHz).
 */
bool chanPlan_extended(uint8_t plan);

#ifdef __cplusplus
}
#endif

#endif /* CHAN_PLANS_H */
