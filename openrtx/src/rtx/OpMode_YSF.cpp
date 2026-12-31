/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/OpMode_YSF.hpp"
#include "rtx/dv_io.h"
#ifdef __ZEPHYR__
#include <zephyr/kernel.h>

/*
 * The voice is decoded on the RTX thread, 20 ms of samples at a time. At the
 * UI's priority (the lowest, no time slicing) a screen redraw held it back
 * and the samples received meanwhile were lost. One level above, as the DMR
 * and P25 receivers; the thread sleeps on the audio streams, the UI runs then.
 */
#define YSF_RX_PRIORITY (K_LOWEST_APPLICATION_THREAD_PRIO - 1)
static int rxPrio;
static bool rxPrioRaised;
#endif

void OpMode_YSF::enable()
{
#ifdef __ZEPHYR__
    if (!rxPrioRaised) {
        rxPrio = k_thread_priority_get(k_current_get());
        if (rxPrio > YSF_RX_PRIORITY)
            k_thread_priority_set(k_current_get(), YSF_RX_PRIORITY);
        rxPrioRaised = true;
    }
#endif
    dv_io_begin(DV_KIND_YSF);
}

void OpMode_YSF::disable()
{
    dv_io_end();
#ifdef __ZEPHYR__
    if (rxPrioRaised) {
        k_thread_priority_set(k_current_get(), rxPrio);
        rxPrioRaised = false;
    }
#endif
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
