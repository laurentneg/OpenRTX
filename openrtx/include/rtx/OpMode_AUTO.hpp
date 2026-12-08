/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPMODE_AUTO_H
#define OPMODE_AUTO_H

#include "rtx/OpMode.hpp"

/**
 * Receive-only monitor: FM, D-STAR, NXDN, C4FM and DMR are all listened
 * for at once and the first one heard is played, whatever the channel
 * settings.
 */
class OpMode_AUTO : public OpMode
{
public:
    void enable();
    void disable();
    void update(rtxStatus_t *const status, const bool newCfg);
    opmode getID();
    bool rxSquelchOpen();
};

#endif /* OPMODE_AUTO_H */
