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

/**
 * \brief D-STAR header fields of the call set with "call DSTAR ...":
 * my=, sfx=, ur=, r1=, r2= words ('_' for a space), as the decoder
 * publishes them in rtxStatus_t.
 *
 * @return true while a D-STAR call with fields is set.
 */
bool emulator_fakeDstar(char my[9], char sfx[5], char ur[9], char r1[9],
                        char r2[9]);

/**
 * Slow-data message of the D-STAR call given with "call DSTAR ... msg=".
 *
 * @param msg: receives it, NUL-terminated.
 * @return true while such a call is on and has one.
 */
bool emulator_fakeDstarMsg(char msg[21]);

#ifdef __cplusplus
}
#endif

#endif /* EMULATOR_CALL_H */
