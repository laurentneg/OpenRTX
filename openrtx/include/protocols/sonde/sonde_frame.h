/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Serial position frame of the sonde overlays of the UV-K1/K5 v3 firmware
 * (uv-k1-k5v3-firmware-custom, App/apps/sonde_usb.h, SONDE_K5_FRAME),
 * byte for byte, so the same map application reads the C62:
 *
 *   AA 55 08  id[12]  lat:i32  lon:i32  alt:i32  01  xor
 *
 * 29 bytes, little-endian, lat/lon in centi-arcseconds (360000 a degree),
 * altitude in metres, source 1 = radiosonde, xor over bytes 2..27.
 */

#ifndef SONDE_FRAME_H
#define SONDE_FRAME_H

#include <stdint.h>
#include "protocols/sonde/sonde_info.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SONDE_FRAME_LEN 29u
#define SONDE_FRAME_SRC 1u

/**
 * \brief Build the serial frame of a decoded position.
 * @param in: decoded sonde.
 * @param out: SONDE_FRAME_LEN bytes.
 */
void sonde_frame_build(const sonde_info_t *in, uint8_t *out);

#ifdef __cplusplus
}
#endif

#endif /* SONDE_FRAME_H */
