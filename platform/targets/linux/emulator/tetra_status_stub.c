/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Display-only stand-in for the C62 emulator. The real status is filled
 * by libtetra, which is not linked on Linux. Menus still compile and
 * draw an idle TETRA screen.
 */

#include <string.h>
#include "protocols/TETRA/TetraStatus.h"

void tetra_getStatus(struct tetraStatus *out)
{
    memset(out, 0, sizeof(*out));
}

unsigned tetra_getOthers(struct tetraSlotCall out[TETRA_SLOTS_OTHERS])
{
    (void)out;
    return 0;
}
