/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_AUTO.hpp"
#include "rtx/dv_io.h"

void OpMode_AUTO::enable()
{
    dv_io_begin(DV_KIND_AUTO);
}

void OpMode_AUTO::disable()
{
    dv_io_end();
}

void OpMode_AUTO::update(rtxStatus_t *const status, const bool newCfg)
{
    (void) newCfg;
    dv_io_update(status);
}

opmode OpMode_AUTO::getID()
{
    return OPMODE_AUTO;
}

bool OpMode_AUTO::rxSquelchOpen()
{
    return dv_io_synced();
}
