/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_NXDN.hpp"
#include "rtx/dv_io.h"

void OpMode_NXDN::enable()
{
    dv_io_begin(DV_KIND_NXDN);
}

void OpMode_NXDN::disable()
{
    dv_io_end();
}

void OpMode_NXDN::update(rtxStatus_t *const status, const bool newCfg)
{
    (void) newCfg;
    dv_io_update(status);
}

opmode OpMode_NXDN::getID()
{
    return OPMODE_NXDN;
}

bool OpMode_NXDN::rxSquelchOpen()
{
    return dv_io_synced();
}
