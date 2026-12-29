/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef VFO_STORE_H
#define VFO_STORE_H

#include <stdbool.h>
#include <stdint.h>
#include "core/state.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What is saved of the two VFOs, by side A and B, not by where they are
 * now: state.channel holds B while dw_side_b is set (dual watch on B,
 * or VFO 2 in single watch), and the radio always starts on A.
 */
typedef struct
{
    const channel_t *vfo_a;  /**< VFO A, its VFO snapshot if on a channel */
    const channel_t *vfo_b;  /**< VFO B, likewise                         */
    uint16_t index_a;        /**< memory channel index of side A          */
    bool mem_a;              /**< side A on a memory channel              */
    uint16_t index_b;        /**< memory channel index of side B          */
    bool mem_b;              /**< side B on a memory channel              */
    bool bank_en_a;          /**< side A uses a bank                      */
    uint16_t bank_a;         /**< its bank                                */
    bool bank_en_b;          /**< side B uses a bank                      */
    uint16_t bank_b;         /**< its bank                                */
} vfoStore_t;

/**
 * \brief The VFOs to save, side A and side B.
 *
 * @param s: the radio state.
 * @param scan_ch: the channel a running scan started from, NULL if none.
 * @param scan_mem: that channel is a memory channel.
 * @param scan_idx: its memory index.
 * @param scan_main: the scanned side is the one in s->channel.
 * @param out: the result.
 */
void vfo_store_get(const state_t *s, const channel_t *scan_ch, bool scan_mem,
                   uint16_t scan_idx, bool scan_main, vfoStore_t *out);

#ifdef __cplusplus
}
#endif

#endif /* VFO_STORE_H */
