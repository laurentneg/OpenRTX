/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Fields of a decoded radiosonde frame. Taken from the Sonde M20 overlay
 * of the UV-K1/K5 v3 firmware (uv-k1-k5v3-firmware-custom,
 * App/apps/sondem20/sonde_info.h, Apache-2.0), unchanged: the first 24
 * bytes are what the serial position frame carries (sonde_frame.h).
 */

#ifndef SONDE_INFO_H
#define SONDE_INFO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char id[12];      /**< Serial number, "YMM-n-bnnnn", NUL terminated  */
    int32_t latS;     /**< Latitude, centi-arcseconds, + north           */
    int32_t lonS;     /**< Longitude, centi-arcseconds, + east           */
    int32_t alt_m;    /**< Altitude, m                                   */
    int16_t vs_dm;    /**< Vertical speed, dm/s (SONDE_HAS_VEL)          */
    int16_t temp_c10; /**< Temperature, 0.1 C (SONDE_HAS_TEMP)           */
    uint8_t hs_ms;    /**< Horizontal speed, m/s (SONDE_HAS_VEL)         */
    uint8_t hdg;      /**< Heading bits 0..7, bit 8 is SONDE_HDG_256     */
    uint8_t flags;    /**< SONDE_HAS_*                                   */
    uint8_t rh;       /**< Relative humidity, %, 255 without a reading   */
    uint16_t tRaw;    /**< Thermistor ADC with its range bits            */
    uint16_t rhQ11;   /**< Humidity ratio, Q11 (SONDE_HAS_RH)            */
    uint16_t tuRaw;   /**< Humidity sensor NTC ADC                       */
} sonde_info_t;

enum {
    SONDE_HAS_POS = 1u,
    SONDE_HAS_ALT = 2u,
    SONDE_HAS_TEMP = 4u,
    SONDE_HAS_RH = 8u,
    SONDE_HAS_VEL = 16u,
    SONDE_HAS_ID = 32u,
    SONDE_HDG_256 = 64u /**< Heading bit 8                             */
};

/** Heading in degrees, 0..359. */
static inline unsigned sonde_heading(const sonde_info_t *in)
{
    return in->hdg + ((in->flags & SONDE_HDG_256) ? 256u : 0u);
}

#ifdef __cplusplus
}
#endif

#endif /* SONDE_INFO_H */
