/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "interfaces/platform.h"
#include "core/cps.h"
#include <string.h>

channel_t cps_getDefaultChannel()
{
    channel_t channel;

    #ifdef PLATFORM_MOD17
    channel.mode      = OPMODE_M17;
    #else
    channel.mode      = OPMODE_FM;
    #endif
    channel.bandwidth = BW_25;
    channel.power     = 1000;   // 1W
    channel.rx_only   = false;  // Enable tx by default

    // Set initial frequency based on supported bands
    const hwInfo_t* hwinfo  = platform_getHwInfo();
    if(hwinfo->uhf_band)
    {
        channel.rx_frequency = 430000000;
        channel.tx_frequency = 430000000;
    }
    else if(hwinfo->vhf_band)
    {
        channel.rx_frequency = 144000000;
        channel.tx_frequency = 144000000;
    }

    memset(&channel.fm, 0, sizeof(channel.fm)); // No CTCSS/DCS

    memset(channel.name, 0, sizeof(channel.name));
    memset(channel.descr, 0, sizeof(channel.descr));
    channel.scanList_index  = 0;
    channel.groupList_index = 0;
    channel.tetra.issi       = 0;
    channel.tetra.listen_all = 1;
    channel.tetra.list_index = 0;
    channel.nxdn_ran = 0;
    channel.nxdn_96 = 0;
    /* 0: the source comes from the channel's identity */
    channel.nxdn_src = 0;
    channel.nxdn_dst = 1;
    channel.ysf_rx_dgid = 0;
    channel.ysf_tx_dgid = 0;
    channel.ysf_narrow = 0;
    channel.ysf_dt = 2;
    memset(channel.ysf_dest, ' ', sizeof(channel.ysf_dest));
    memcpy(channel.ysf_dest, "ALL", 3);
    memset(channel.dstar_ur, ' ', sizeof(channel.dstar_ur));
    memcpy(channel.dstar_ur, "CQCQCQ  ", 8);
    memset(channel.dstar_rpt1, ' ', sizeof(channel.dstar_rpt1));
    memcpy(channel.dstar_rpt1, "DIRECT  ", 8);
    memset(channel.dstar_rpt2, ' ', sizeof(channel.dstar_rpt2));
    memcpy(channel.dstar_rpt2, "DIRECT  ", 8);
    channel.dpmr_own = 0;
    channel.identity = 0;
    channel.dpmr_called = 1;
    return channel;
}
