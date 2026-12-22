/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "c62_storage.h"
#include "channels_c62.h"
#include "identities_c62.h"
#include "scan_ranges_c62.h"
#include "interfaces/nvmem.h"
#include "interfaces/platform.h"
#include "core/dual_watch.h"
#include "rtx/rtx.h"
#include <string.h>

/*
 * Settings, VFOs, channels and TETRA data live in c62_storage. The generic
 * area table stays empty so nvmem_access.c can link.
 */
const struct nvmTable nvmTab = {
    .areas = NULL,
    .nbAreas = 0,
};

void nvm_init()
{
    c62_storage_load();
}

void nvm_terminate()
{
    c62_storage_save();
}

void nvm_readCalibData(void *buf)
{
    (void)buf;
}

void nvm_readHwInfo(hwInfo_t *info)
{
    (void)info;
}

int nvm_readVfoChannelData(channel_t *channel)
{
    c62_storage_t *s;

    if (channel == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    c62_channel_load(channel, &s->vfo_a, &s->vfo_dv[0]);
    channel->identity = c62_identityVfo(0);
    c62_storage_unlock();
    return 0;
}

int nvm_readSettings(settings_t *settings)
{
    c62_storage_t *s;

    if (settings == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    c62_settings_load(settings, s);
    c62_storage_unlock();
    return 0;
}

int nvm_writeSettings(const settings_t *settings)
{
    c62_storage_t *s;

    if (settings == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    if (c62_settings_differ(s, settings))
    {
        c62_settings_store(s, settings);
        c62_storage_mark_dirty_held();
    }
    c62_storage_unlock();
    return 0;
}

int nvm_writeSettingsAndVfo(const settings_t *settings, const channel_t *vfo)
{
    c62_storage_t *s;

    if (settings == NULL || vfo == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    {
        c62_channel_prefix_t prefix;
        dvChan_t dv;

        c62_channel_store(&prefix, &dv, vfo);
        if (c62_settings_differ(s, settings) ||
            memcmp(&s->vfo_a, &prefix, sizeof(prefix)) != 0 ||
            memcmp(&s->vfo_dv[0], &dv, sizeof(dv)) != 0)
        {
            c62_settings_store(s, settings);
            s->vfo_a    = prefix;
            s->vfo_dv[0] = dv;
            c62_storage_mark_dirty_held();
        }
    }
    c62_storage_unlock();
    c62_identitySetVfo(0, vfo->identity);
    return 0;
}

int nvm_readDwChannelData(channel_t *channel)
{
    c62_storage_t *s;

    if (channel == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    c62_channel_load(channel, &s->vfo_b, &s->vfo_dv[1]);
    channel->identity = c62_identityVfo(1);
    c62_storage_unlock();
    return 0;
}

int nvm_writeDwChannelData(const channel_t *channel)
{
    c62_storage_t *s;

    if (channel == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    {
        c62_channel_prefix_t prefix;
        dvChan_t dv;

        c62_channel_store(&prefix, &dv, channel);
        if (memcmp(&s->vfo_b, &prefix, sizeof(prefix)) != 0 ||
            memcmp(&s->vfo_dv[1], &dv, sizeof(dv)) != 0)
        {
            s->vfo_b = prefix;
            s->vfo_dv[1] = dv;
            c62_storage_mark_dirty_held();
        }
    }
    c62_storage_unlock();
    c62_identitySetVfo(1, channel->identity);
    return 0;
}

int nvm_readTetraGroups(tetraGroup_t *groups)
{
    c62_storage_t *s;

    if (groups == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    memcpy(groups, s->tetra_groups, sizeof(s->tetra_groups));
    c62_storage_unlock();
    return 0;
}

int nvm_writeTetraGroups(const tetraGroup_t *groups)
{
    c62_storage_t *s;

    if (groups == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    if (memcmp(s->tetra_groups, groups, sizeof(s->tetra_groups)) != 0)
    {
        memcpy(s->tetra_groups, groups, sizeof(s->tetra_groups));
        c62_storage_mark_dirty_held();
    }
    c62_storage_unlock();
    return 0;
}

int nvm_readTetraLists(tetraGroupList_t *lists)
{
    c62_storage_t *s;

    if (lists == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    memcpy(lists, s->tetra_lists, sizeof(s->tetra_lists));
    c62_storage_unlock();
    return 0;
}

int nvm_writeTetraLists(const tetraGroupList_t *lists)
{
    c62_storage_t *s;

    if (lists == NULL)
        return -1;

    s = c62_storage_get();
    c62_storage_lock();
    if (memcmp(s->tetra_lists, lists, sizeof(s->tetra_lists)) != 0)
    {
        memcpy(s->tetra_lists, lists, sizeof(s->tetra_lists));
        c62_storage_mark_dirty_held();
    }
    c62_storage_unlock();
    return 0;
}

int nvm_readUiChannelState(uint16_t *channel_index, uint8_t *ui_screen,
                           bool *bank_enabled, uint16_t *bank)
{
    c62_storage_t *s = c62_storage_get();

    c62_storage_lock();
    if (channel_index != NULL)
        *channel_index = s->channel_index;
    if (ui_screen != NULL)
        *ui_screen = s->ui_screen;
    if (bank_enabled != NULL)
        *bank_enabled = s->bank_enabled != 0;
    if (bank != NULL)
        *bank = s->bank;
    c62_storage_unlock();
    return 0;
}

int nvm_writeUiChannelState(uint16_t channel_index, uint8_t ui_screen,
                            bool bank_enabled, uint16_t bank)
{
    c62_storage_t *s = c62_storage_get();

    c62_storage_lock();
    if (s->channel_index != channel_index || s->ui_screen != ui_screen ||
        s->bank_enabled != (bank_enabled ? 1 : 0) || s->bank != bank)
    {
        s->channel_index = channel_index;
        s->ui_screen     = ui_screen;
        s->bank_enabled  = bank_enabled ? 1 : 0;
        s->bank          = bank;
        c62_storage_mark_dirty_held();
    }
    c62_storage_unlock();
    return 0;
}

int nvm_readDvConfig(dvConfig_t *cfg)
{
    c62_storage_t *s;

    if (cfg == NULL)
        return -1;
    s = c62_storage_get();
    c62_storage_lock();
    *cfg = s->dv;
    c62_storage_unlock();
    dv_config_clean(cfg);
    return 0;
}

int nvm_readDmrConfig(dmrConfig_t *cfg)
{
    c62_storage_t *s;

    if (cfg == NULL)
        return -1;
    s = c62_storage_get();
    c62_storage_lock();
    *cfg = s->dmr;
    c62_storage_unlock();
    return 0;
}

int nvm_writeDmrConfig(const dmrConfig_t *cfg)
{
    c62_storage_t *s;

    if (cfg == NULL)
        return -1;
    s = c62_storage_get();
    c62_storage_lock();
    if (memcmp(&s->dmr, cfg, sizeof(s->dmr)) != 0)
    {
        s->dmr = *cfg;
        c62_storage_mark_dirty_held();
    }
    c62_storage_unlock();
    return 0;
}

int nvm_writeDvConfig(const dvConfig_t *cfg)
{
    c62_storage_t *s;

    if (cfg == NULL)
        return -1;
    s = c62_storage_get();
    c62_storage_lock();
    if (memcmp(&s->dv, cfg, sizeof(s->dv)) != 0)
    {
        s->dv = *cfg;
        c62_storage_mark_dirty_held();
    }
    c62_storage_unlock();
    return 0;
}

void nvm_poll(void)
{
    /*
     * No flash erase or write during a transmission or a reception: the
     * code runs from that flash, and an erase stalls it for tens of ms,
     * long enough to break D-STAR voice frames. The changes wait in RAM
     * and are written once the channel is quiet. nvm_flush (power off)
     * still writes at once.
     * A digital call goes on for up to 400 ms after PTT release, where
     * holes of 150 ms were recorded on the air on 2026-12-22: the receiver
     * loses the frame timing there.
     */
    if (platform_getPttStatus() || rtx_transmitting() ||
        dual_watch_rx_active())
        return;
    c62_storage_poll();
    c62_channels_poll();
    c62_identities_poll();
    c62_scan_ranges_poll();
}

void nvm_flush(void)
{
    c62_storage_save();
    c62_channels_flush();
    c62_identities_flush();
    c62_scan_ranges_flush();
}
