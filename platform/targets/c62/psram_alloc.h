/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef C62_PSRAM_ALLOC_H
#define C62_PSRAM_ALLOC_H

#include <stddef.h>

/*
 * Large blocks for Codec2 and the vocoder. Newlib malloc is only the
 * SRAM left after the image, which is not enough for either of them.
 */
#ifdef __cplusplus
extern "C" {
#endif

void *psram_alloc(size_t size);
void psram_free(void *ptr);
int psram_owns(const void *ptr);

#ifdef __cplusplus
}
#endif

#endif
