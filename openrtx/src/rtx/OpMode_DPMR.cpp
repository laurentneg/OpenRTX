/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_DPMR.hpp"
#include "rtx/dv_io.h"

void OpMode_DPMR::enable()
{
    dv_io_begin(DV_KIND_DPMR);
}

void OpMode_DPMR::disable()
{
    dv_io_end();
}

void OpMode_DPMR::update(rtxStatus_t *const status, const bool newCfg)
{
    (void) newCfg;
    dv_io_update(status);
}

opmode OpMode_DPMR::getID()
{
    return OPMODE_DPMR;
}

bool OpMode_DPMR::rxSquelchOpen()
{
    return dv_io_synced();
}
