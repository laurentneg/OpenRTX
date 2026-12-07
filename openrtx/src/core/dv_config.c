/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/dv_config.h"
#include <string.h>

void dv_config_defaults(dvConfig_t *cfg, const char *callsign)
{
    size_t i;
    size_t n;

    if (cfg == NULL)
        return;

    memset(cfg, ' ', 8 + 8 + 8 + 8);
    memset(cfg->dstar_sfx, ' ', sizeof(cfg->dstar_sfx));
    memset(cfg->dstar_msg, 0, sizeof(cfg->dstar_msg));
    memcpy(cfg->dstar_ur, "CQCQCQ  ", 8);
    memcpy(cfg->dstar_rpt1, "DIRECT  ", 8);
    memcpy(cfg->dstar_rpt2, "DIRECT  ", 8);

    n = 0;
    if (callsign != NULL) {
        while (n < 8 && callsign[n] != '\0')
            n++;
        memcpy(cfg->dstar_my, callsign, n);
    }
    for (i = n; i < 8; i++)
        cfg->dstar_my[i] = ' ';

    cfg->nxdn_src    = 1;
    cfg->nxdn_dst    = 1;
    cfg->nxdn_ran    = 0;
    cfg->nxdn_96     = 0;
    cfg->_pad[0]     = 0;
    cfg->_pad[1]     = 0;
    cfg->dpmr_own    = 1;
    cfg->dpmr_called = 1;
    cfg->ysf_rx_dgid = 0;
    cfg->ysf_tx_dgid = 0;
    cfg->ysf_narrow  = 0;
    cfg->ysf_dt      = 2;
    memset(cfg->ysf_dest, ' ', sizeof(cfg->ysf_dest));
    memset(cfg->ysf_src, ' ', sizeof(cfg->ysf_src));
    memset(cfg->ysf_down, ' ', sizeof(cfg->ysf_down));
    memset(cfg->ysf_up, ' ', sizeof(cfg->ysf_up));
    memcpy(cfg->ysf_dest, "ALL", 3);
    n = 0;
    if (callsign != NULL) {
        while (n < 10 && callsign[n] != '\0')
            n++;
        if (n > 10)
            n = 10;
        memcpy(cfg->ysf_src, callsign, n);
    }
}

/*
 * Platforms other than the C62 keep the addresses in RAM only.
 * nvmem_c62.c provides the real functions.
 */
__attribute__((weak))
int nvm_readDvConfig(dvConfig_t *cfg)
{
    (void) cfg;
    return -1;
}

__attribute__((weak))
int nvm_writeDvConfig(const dvConfig_t *cfg)
{
    (void) cfg;
    return 0;
}
