/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef EMULATOR_CALL_H
#define EMULATOR_CALL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * \brief Digital call set with the emulator "call" shell command.
 *
 * The emulator has no digital demodulator. This lets the call screen be
 * drawn with the same peer text a radio would decode.
 *
 * @param mode: receives the OPMODE_* of the call.
 * @param text: receives the peer text, as rtxStatus_t.dv_rx.
 * @param len: size of text.
 * @return true while a call is set.
 */
bool emulator_fakeCall(uint8_t *mode, char *text, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* EMULATOR_CALL_H */
