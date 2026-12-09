/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Identity table of the emulator: identities.bin next to state.bin, in
 * $XDG_STATE_HOME/OpenRTX/ or ~/.local/state/OpenRTX/. Channels and VFOs
 * keep their identity in channel_t, stored whole by the emulator.
 */

#include <stdio.h>
#include <stdlib.h>
#include "core/identity.h"

static void idPath(char *buf, size_t len)
{
    const char *state = getenv("XDG_STATE_HOME");
    const char *home = getenv("HOME");

    if (state != NULL)
        snprintf(buf, len, "%s/OpenRTX/identities.bin", state);
    else
        snprintf(buf, len, "%s/.local/state/OpenRTX/identities.bin",
                 home ? home : ".");
}

int nvm_readIdentities(identityTable_t *t)
{
    char path[512];
    FILE *f;
    int ret = -1;

    idPath(path, sizeof(path));
    f = fopen(path, "rb");
    if (f == NULL)
        return -1;
    if (fread(t, sizeof(*t), 1, f) == 1)
        ret = 0;
    fclose(f);
    return ret;
}

int nvm_writeIdentities(const identityTable_t *t)
{
    char path[512];
    FILE *f;
    int ret = -1;

    idPath(path, sizeof(path));
    f = fopen(path, "wb");
    if (f == NULL)
        return -1;
    if (fwrite(t, sizeof(*t), 1, f) == 1)
        ret = 0;
    fclose(f);
    return ret;
}
