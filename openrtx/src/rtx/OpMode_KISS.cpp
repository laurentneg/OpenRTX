/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_KISS.hpp"
#include "rtx/kiss_tnc.h"

void OpMode_KISS::enable()
{
    kiss_tnc_begin();
}

void OpMode_KISS::disable()
{
    kiss_tnc_end();
}

void OpMode_KISS::update(rtxStatus_t *const status, const bool newCfg)
{
    (void)newCfg;
    kiss_tnc_update(status);
}

opmode OpMode_KISS::getID()
{
    return OPMODE_KISS;
}

bool OpMode_KISS::rxSquelchOpen()
{
    return kiss_tnc_busy();
}
