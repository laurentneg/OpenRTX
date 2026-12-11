/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/dv_config.h"
#include <string.h>

bool dv_text_clean(char *s, size_t n)
{
    bool end = false;
    bool changed = false;
    size_t i;

    if (s == NULL)
        return false;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char) s[i];

        if (c == '\0')
            end = true;
        if (end || c < 0x20 || c >= 0x7f) {
            if (c != ' ')
                changed = true;
            s[i] = ' ';
        }
    }
    return changed;
}

bool dv_config_clean(dvConfig_t *cfg)
{
    bool c = false;

    if (cfg == NULL)
        return false;
    c |= dv_text_clean(cfg->dstar_my, sizeof(cfg->dstar_my));
    c |= dv_text_clean(cfg->dstar_ur, sizeof(cfg->dstar_ur));
    c |= dv_text_clean(cfg->dstar_rpt1, sizeof(cfg->dstar_rpt1));
    c |= dv_text_clean(cfg->dstar_rpt2, sizeof(cfg->dstar_rpt2));
    c |= dv_text_clean(cfg->dstar_sfx, sizeof(cfg->dstar_sfx));
    c |= dv_text_clean(cfg->ysf_dest, sizeof(cfg->ysf_dest));
    c |= dv_text_clean(cfg->ysf_src, sizeof(cfg->ysf_src));
    c |= dv_text_clean(cfg->ysf_down, sizeof(cfg->ysf_down));
    c |= dv_text_clean(cfg->ysf_up, sizeof(cfg->ysf_up));
    return c;
}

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
void dmr_config_defaults(dmrConfig_t *cfg)
{
    if (cfg == NULL)
        return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->my_id   = 1;
    cfg->moni_cc = 0;
    cfg->moni_tg = 1;
}

const char *dmr_contact_name(const dmrEntry_t *contacts, uint32_t id,
                             bool priv)
{
    size_t i;

    if (contacts == NULL || id == 0)
        return NULL;
    for (i = 0; i < DMR_CONTACT_MAX; i++) {
        const dmrEntry_t *c = &contacts[i];

        if ((c->id & DMR_ID_MAX) != id)
            continue;
        if (((c->id & DMR_CONTACT_PRIVATE) != 0) != priv)
            continue;
        if (c->name[0] == '\0')
            return NULL;
        return c->name;
    }
    return NULL;
}

__attribute__((weak))
int nvm_readDmrConfig(dmrConfig_t *cfg)
{
    (void) cfg;
    return -1;
}

__attribute__((weak))
int nvm_writeDmrConfig(const dmrConfig_t *cfg)
{
    (void) cfg;
    return 0;
}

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
