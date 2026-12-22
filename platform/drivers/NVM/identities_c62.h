/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef IDENTITIES_C62_H
#define IDENTITIES_C62_H

#include <stdint.h>

/*
 * Identity area of the C62 storage partition, at 0xC000: two 4 KiB
 * pages, the one with the higher sequence is live. It holds the identity
 * table and the identity of each memory channel and of both VFOs, which
 * the channel image does not store. See scripts/c62_chirp.py.
 */

/**
 * Identity of memory channel pos (0..63), 0 when unset. Only read once,
 * to fill the channel area (c62_chan_area.h), which keeps the identity
 * of each channel since.
 */
uint8_t c62_identityChannel(uint16_t pos);

void c62_identitySetChannel(uint16_t pos, uint8_t identity);

/** Identity of VFO A (side 0) or B (side 1). */
uint8_t c62_identityVfo(uint8_t side);

void c62_identitySetVfo(uint8_t side, uint8_t identity);

/** Write the area if it changed a second ago or more. */
void c62_identities_poll(void);

/** Write the area now if it changed. */
void c62_identities_flush(void);

#endif /* IDENTITIES_C62_H */
