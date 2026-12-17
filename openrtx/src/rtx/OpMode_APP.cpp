/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_APP.hpp"
#include "core/app_host.h"

void OpMode_APP::enable()
{
    app_host_rxEnable();
}

void OpMode_APP::disable()
{
    app_host_rxDisable();
}

void OpMode_APP::update(rtxStatus_t *const status, const bool newCfg)
{
    (void)newCfg;
    app_host_rxUpdate(status);
}

opmode OpMode_APP::getID()
{
    return OPMODE_APP;
}

bool OpMode_APP::rxSquelchOpen()
{
    return app_host_busy();
}
