/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "interfaces/platform.h"
#include "core/cps.h"
#include <string.h>

const uint16_t ctcss_tone[CTCSS_FREQ_NUM] =
{
    670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035,
    1072, 1109, 1148, 1188, 1230, 1273, 1318, 1365, 1413, 1462, 1514, 1567,
    1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928,
    1966, 1995, 2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541
};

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

    channel.fm.rxToneEn = 0; //disabled
    channel.fm.rxTone   = 0; //and no ctcss/dcs selected
    channel.fm.txToneEn = 0;
    channel.fm.txTone   = 0;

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
