/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Scan lists of the emulator: scan_ranges.bin and scan_banks.bin next to
 * state.bin, in $XDG_STATE_HOME/OpenRTX/ or ~/.local/state/OpenRTX/.
 */

#include <stdio.h>
#include <stdlib.h>
#include "core/scan_ranges.h"
#include "core/scan_banks.h"

static void srPath(char *buf, size_t len, const char *name)
{
    const char *state = getenv("XDG_STATE_HOME");
    const char *home = getenv("HOME");

    if (state != NULL)
        snprintf(buf, len, "%s/OpenRTX/%s", state, name);
    else
        snprintf(buf, len, "%s/.local/state/OpenRTX/%s", home ? home : ".",
                 name);
}

int nvm_readScanRanges(scanRangeTable_t *t)
{
    char path[512];
    FILE *f;
    int ret = -1;

    srPath(path, sizeof(path), "scan_ranges.bin");
    f = fopen(path, "rb");
    if (f == NULL)
        return -1;
    if (fread(t, sizeof(*t), 1, f) == 1 && (t->flags & SCAN_RANGES_VALID))
        ret = 0;
    fclose(f);
    return ret;
}

int nvm_writeScanRanges(const scanRangeTable_t *t)
{
    char path[512];
    FILE *f;
    int ret = -1;

    srPath(path, sizeof(path), "scan_ranges.bin");
    f = fopen(path, "wb");
    if (f == NULL)
        return -1;
    if (fwrite(t, sizeof(*t), 1, f) == 1)
        ret = 0;
    fclose(f);
    return ret;
}

int nvm_readScanBanks(scanBankTable_t *t)
{
    char path[512];
    FILE *f;
    int ret = -1;

    srPath(path, sizeof(path), "scan_banks.bin");
    f = fopen(path, "rb");
    if (f == NULL)
        return -1;
    if (fread(t, sizeof(*t), 1, f) == 1 && (t->flags & SCAN_BANKS_VALID))
        ret = 0;
    fclose(f);
    return ret;
}

int nvm_writeScanBanks(const scanBankTable_t *t)
{
    char path[512];
    FILE *f;
    int ret = -1;

    srPath(path, sizeof(path), "scan_banks.bin");
    f = fopen(path, "wb");
    if (f == NULL)
        return -1;
    if (fwrite(t, sizeof(*t), 1, f) == 1)
        ret = 0;
    fclose(f);
    return ret;
}
