/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DUAL_WATCH_H
#define DUAL_WATCH_H

#include <stdbool.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * True when the current RX side has usable audio: FM, AM or SSB
 * squelch open, or digital voice (M17 LSF / TETRA voice).
 * Ignores PTT / TX.
 *
 * @return true if receive audio is active on state.channel.
 */
bool dual_watch_rx_active(void);

/**
 * Run one dual-watch tick. When dual watch is enabled and the current RX
 * side has been quiet for the configured dwell time, swap A/B RX and
 * request an RTX resync. Edit focus is unchanged.
 *
 * @param sync_rtx: set to true when the active channel was swapped or TX
 *                  focus requires a reconfigure.
 */
void dual_watch_task(bool *sync_rtx);

/** @return the dual-watch hold time (Settings > Dual watch), in ms. */
uint32_t dual_watch_hold_ms(void);

/**
 * Notify dual watch that RX activity was observed on the current side.
 */
void dual_watch_note_activity(void);

/**
 * Manually swap the RX dual-watch side (A <-> B). Does not change edit focus.
 *
 * @param sync_rtx: set to true when the swap requires an RTX resync.
 */
void dual_watch_swap(bool *sync_rtx);

/**
 * Toggle which VFO (A/B) receives keyboard edits and TX.
 */
void dual_watch_toggle_focus(void);

/**
 * Channel currently under edit / TX focus.
 *
 * @return pointer into state.channel or state.dw_channel.
 */
channel_t *dual_watch_focus_channel(void);

/**
 * Resolve stable A/B channel pointers from the current RX swap state.
 *
 * @param ch_a: receives pointer to VFO A.
 * @param ch_b: receives pointer to VFO B.
 */
void dual_watch_get_ab(channel_t **ch_a, channel_t **ch_b);

/**
 * \brief Whether the user is editing: quick menu, a menu or an editor.
 *
 * Provided by the UI (weak default: never). While it is true the
 * receiver stays on the edited VFO and the A/B alternation stops; it
 * starts again when the main screen is back.
 *
 * @return true while editing.
 */
bool dual_watch_paused(void);

#ifdef __cplusplus
}
#endif

#endif /* DUAL_WATCH_H */
