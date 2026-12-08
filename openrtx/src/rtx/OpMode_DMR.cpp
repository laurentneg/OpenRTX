/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_DMR.hpp"
#include "rtx/dv_io.h"

void OpMode_DMR::enable()
{
    dv_io_begin(DV_KIND_DMR);
}

void OpMode_DMR::disable()
{
    dv_io_end();
}

void OpMode_DMR::update(rtxStatus_t *const status, const bool newCfg)
{
    (void) newCfg;
    dv_io_update(status);
}

opmode OpMode_DMR::getID()
{
    return OPMODE_DMR;
}

bool OpMode_DMR::rxSquelchOpen()
{
    return dv_io_synced();
}
