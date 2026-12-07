/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_YSF.hpp"
#include "rtx/dv_io.h"

void OpMode_YSF::enable()
{
    dv_io_begin(DV_KIND_YSF);
}

void OpMode_YSF::disable()
{
    dv_io_end();
}

void OpMode_YSF::update(rtxStatus_t *const status, const bool newCfg)
{
    (void) newCfg;
    dv_io_update(status);
}

opmode OpMode_YSF::getID()
{
    return OPMODE_YSF;
}

bool OpMode_YSF::rxSquelchOpen()
{
    return dv_io_synced();
}
