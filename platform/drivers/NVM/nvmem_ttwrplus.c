/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <zephyr/storage/flash_map.h>
#include <zephyr/drivers/flash.h>
#include "interfaces/nvmem.h"
#include "flash_zephyr.h"

ZEPHYR_FLASH_DEVICE_DEFINE(eflash, flash);

static const struct nvmDescriptor nvMemory =
{
    .name       = "External flash",
    .dev        = &eflash,
    .baseAddr   = 0x00000000,
    .size       = FIXED_PARTITION_SIZE(storage_partition),
    .nbPart     = 0,
    .partitions = NULL
};

const struct nvmTable nvmTab = {
    .areas = &nvMemory,
    .nbAreas = 1,
};

void nvm_init()
{
    zephirFlash_init(&eflash);
}

void nvm_terminate()
{

}

void nvm_readCalibData(void *buf)
{
    (void) buf;
}

void nvm_readHwInfo(hwInfo_t *info)
{
    (void) info;
}

int nvm_readVfoChannelData(channel_t *channel)
{
    (void) channel;

    return -1;
}

int nvm_readSettings(settings_t *settings)
{
    (void) settings;

    return -1;
}

int nvm_writeSettings(const settings_t *settings)
{
    (void) settings;

    return -1;
}

int nvm_writeSettingsAndVfo(const settings_t *settings, const channel_t *vfo)
{
    (void) settings;
    (void) vfo;

    return -1;
}

int nvm_readDwChannelData(channel_t *channel)
{
    (void) channel;
    return -1;
}

int nvm_writeDwChannelData(const channel_t *channel)
{
    (void) channel;
    return -1;
}

int nvm_readTetraGroups(tetraGroup_t *groups)
{
    (void) groups;
    return -1;
}

int nvm_writeTetraGroups(const tetraGroup_t *groups)
{
    (void) groups;
    return -1;
}

int nvm_readTetraLists(tetraGroupList_t *lists)
{
    (void) lists;
    return -1;
}

int nvm_writeTetraLists(const tetraGroupList_t *lists)
{
    (void) lists;
    return -1;
}

int nvm_readUiChannelState(uint16_t *channel_index, uint8_t *ui_screen,
                           bool *bank_enabled, uint16_t *bank)
{
    (void) channel_index;
    (void) ui_screen;
    (void) bank_enabled;
    (void) bank;
    return -1;
}

int nvm_writeUiChannelState(uint16_t channel_index, uint8_t ui_screen,
                            bool bank_enabled, uint16_t bank)
{
    (void) channel_index;
    (void) ui_screen;
    (void) bank_enabled;
    (void) bank;
    return -1;
}

void nvm_poll(void)
{
}

void nvm_flush(void)
{
}

