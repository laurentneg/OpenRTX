/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * dv_io.c for tests/unit/dv_io_tx.cpp: its vocoder check answers yes
 * (the host has no vocoder, voice goes out as coded silence), the rest
 * is the real code.
 */
#define mbe_can_encode      dv_io_test_can_encode
#define mbe_prepare_imbe_vw dv_io_test_prepare_imbe_vw
#include "../../openrtx/src/rtx/dv_io.c"
