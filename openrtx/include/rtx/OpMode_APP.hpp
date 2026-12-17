/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPMODE_APP_H
#define OPMODE_APP_H

#include "rtx/OpMode.hpp"

/**
 * The receiver given to a loadable app (Menu > Apps, core/app_host.h):
 * the flat discriminator at 48 kHz goes to the app, which may also send
 * bursts. Only an app's screen selects it (state.app_opmode).
 */
class OpMode_APP : public OpMode
{
public:
    void enable();
    void disable();
    void update(rtxStatus_t *const status, const bool newCfg);
    opmode getID();
    bool rxSquelchOpen();
};

#endif /* OPMODE_APP_H */
