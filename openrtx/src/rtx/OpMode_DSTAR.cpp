/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_DSTAR.hpp"
#include "rtx/dv_io.h"

void OpMode_DSTAR::enable()
{
    dv_io_begin(DV_KIND_DSTAR);
}

void OpMode_DSTAR::disable()
{
    dv_io_end();
}

void OpMode_DSTAR::update(rtxStatus_t *const status, const bool newCfg)
{
    (void) newCfg;
    dv_io_update(status);
}

opmode OpMode_DSTAR::getID()
{
    return OPMODE_DSTAR;
}

bool OpMode_DSTAR::rxSquelchOpen()
{
    return dv_io_synced();
}
