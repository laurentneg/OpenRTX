/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "interfaces/cps_io.h"
#include "interfaces/nvmem.h"

/*
 * The memory writes the channel editor and the settings save call, for the
 * radios whose drivers cannot write their codeplug or settings yet (MDx,
 * GDx): the change stays in RAM. A driver that writes defines its own.
 */

__attribute__((weak)) int cps_writeChannel(channel_t channel, uint16_t pos)
{
    (void)channel;
    (void)pos;
    return -1;
}

__attribute__((weak)) int cps_deleteChannel(channel_t channel, uint16_t pos)
{
    (void)channel;
    (void)pos;
    return -1;
}

__attribute__((weak)) int nvm_writeSettings(const settings_t *settings)
{
    (void)settings;
    return -1;
}
