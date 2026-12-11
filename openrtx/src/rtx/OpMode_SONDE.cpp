/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_SONDE.hpp"
#include "rtx/sonde_rx.h"

void OpMode_SONDE::enable()
{
    sonde_rx_begin();
}

void OpMode_SONDE::disable()
{
    sonde_rx_end();
}

void OpMode_SONDE::update(rtxStatus_t *const status, const bool newCfg)
{
    (void)newCfg;
    sonde_rx_update(status);
}

opmode OpMode_SONDE::getID()
{
    return OPMODE_SONDE;
}

bool OpMode_SONDE::rxSquelchOpen()
{
    return sonde_rx_active();
}
