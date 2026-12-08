/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPMODE_DMR_H
#define OPMODE_DMR_H

#include "rtx/OpMode.hpp"

class OpMode_DMR : public OpMode
{
public:
    void enable();
    void disable();
    void update(rtxStatus_t *const status, const bool newCfg);
    opmode getID();
    bool rxSquelchOpen();
};

#endif /* OPMODE_DMR_H */
