/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Scan ranges of the emulator: scan_ranges.bin next to state.bin, in
 * $XDG_STATE_HOME/OpenRTX/ or ~/.local/state/OpenRTX/.
 */

#include <stdio.h>
#include <stdlib.h>
#include "core/scan_ranges.h"

static void srPath(char *buf, size_t len)
{
    const char *state = getenv("XDG_STATE_HOME");
    const char *home = getenv("HOME");

    if (state != NULL)
        snprintf(buf, len, "%s/OpenRTX/scan_ranges.bin", state);
    else
        snprintf(buf, len, "%s/.local/state/OpenRTX/scan_ranges.bin",
                 home ? home : ".");
}

int nvm_readScanRanges(scanRangeTable_t *t)
{
    char path[512];
    FILE *f;
    int ret = -1;

    srPath(path, sizeof(path));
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

    srPath(path, sizeof(path));
    f = fopen(path, "wb");
    if (f == NULL)
        return -1;
    if (fwrite(t, sizeof(*t), 1, f) == 1)
        ret = 0;
    fclose(f);
    return ret;
}
