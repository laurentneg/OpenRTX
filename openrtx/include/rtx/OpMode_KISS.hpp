/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPMODE_KISS_H
#define OPMODE_KISS_H

#include "rtx/OpMode.hpp"

/**
 * KISS TNC: AFSK 1200 on the air, KISS on the serial link of the radio
 * (rtx/kiss_tnc.h). No audio; it keys the transmitter itself.
 */
class OpMode_KISS : public OpMode
{
public:
    void enable();
    void disable();
    void update(rtxStatus_t *const status, const bool newCfg);
    opmode getID();
    bool rxSquelchOpen();
};

#endif /* OPMODE_KISS_H */
