/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SCAN_RANGES_C62_H
#define SCAN_RANGES_C62_H

/** Write the scan lists area if it changed a second ago or more. */
void c62_scan_ranges_poll(void);

/** Write the scan lists area now if it changed. */
void c62_scan_ranges_flush(void);

#endif /* SCAN_RANGES_C62_H */
