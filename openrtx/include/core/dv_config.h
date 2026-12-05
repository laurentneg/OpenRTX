/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DV_CONFIG_H
#define DV_CONFIG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * One set of D-STAR / NXDN / dPMR addresses for the whole radio.
 * It does not fit in the 5-byte channel union, so it lives once in
 * the C62 image, after the channels.
 */
typedef struct
{
    char     dstar_my[8];
    char     dstar_ur[8];
    char     dstar_rpt1[8];
    char     dstar_rpt2[8];
    char     dstar_sfx[4];
    char     dstar_msg[20];
    uint16_t nxdn_src;
    uint16_t nxdn_dst;
    uint8_t  nxdn_ran;
    uint8_t  nxdn_96;     /* 0 = 6.25 kHz, 1 = 12.5 kHz */
    uint8_t  _pad[2];
    uint32_t dpmr_own;    /* 24 bits used */
    uint32_t dpmr_called;
}
__attribute__((packed)) dvConfig_t;

/**
 * \brief Fill addresses used until the operator changes them.
 *
 * D-STAR fields are space padded to 8 characters. callsign may be NULL.
 */
void dv_config_defaults(dvConfig_t *cfg, const char *callsign);

/**
 * \brief Read the saved digital-voice addresses.
 *
 * @return 0 on success, -1 when this platform does not store them.
 */
int nvm_readDvConfig(dvConfig_t *cfg);

/**
 * \brief Write the digital-voice addresses.
 *
 * @return 0 on success, -1 on failure.
 */
int nvm_writeDvConfig(const dvConfig_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* DV_CONFIG_H */
