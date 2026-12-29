/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/vfo_store.h"

void vfo_store_get(const state_t *s, const channel_t *scan_ch, bool scan_mem,
                   uint16_t scan_idx, bool scan_main, vfoStore_t *out)
{
    /* "main" is the side in s->channel, "other" the one in dw_channel */
    const channel_t *main_vfo = s->channel_is_mem ? &s->vfo_channel
                                                  : &s->channel;
    const channel_t *other_vfo = s->dw_is_mem ? &s->dw_vfo_channel
                                              : &s->dw_channel;
    uint16_t main_idx = s->channel_index;
    uint16_t other_idx = s->dw_channel_index;
    bool main_mem = s->channel_is_mem;
    bool other_mem = s->dw_is_mem;

    /* While scanning, the scanned side is saved as the scan started. */
    if (scan_ch != NULL && scan_main)
    {
        if (!scan_mem)
            main_vfo = scan_ch;
        main_idx = scan_idx;
        main_mem = scan_mem;
    }
    else if (scan_ch != NULL)
    {
        if (!scan_mem)
            other_vfo = scan_ch;
        other_idx = scan_idx;
        other_mem = scan_mem;
    }

    if (s->dw_side_b)
    {
        out->vfo_a = other_vfo;
        out->vfo_b = main_vfo;
        out->index_a = other_idx;
        out->mem_a = other_mem;
        out->index_b = main_idx;
        out->mem_b = main_mem;
        out->bank_en_a = s->dw_bank_enabled;
        out->bank_a = s->dw_bank;
        out->bank_en_b = s->bank_enabled;
        out->bank_b = s->bank;
    }
    else
    {
        out->vfo_a = main_vfo;
        out->vfo_b = other_vfo;
        out->index_a = main_idx;
        out->mem_a = main_mem;
        out->index_b = other_idx;
        out->mem_b = other_mem;
        out->bank_en_a = s->bank_enabled;
        out->bank_a = s->bank;
        out->bank_en_b = s->dw_bank_enabled;
        out->bank_b = s->dw_bank;
    }
}
