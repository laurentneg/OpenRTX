/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPMODE_SONDE_H
#define OPMODE_SONDE_H

#include "rtx/OpMode.hpp"

/**
 * Radiosonde receive: M20 frames from the flat discriminator, no audio,
 * no transmit (rtx/sonde_rx.h).
 */
class OpMode_SONDE : public OpMode
{
public:
    void enable();
    void disable();
    void update(rtxStatus_t *const status, const bool newCfg);
    opmode getID();
    bool rxSquelchOpen();
};

#endif /* OPMODE_SONDE_H */
