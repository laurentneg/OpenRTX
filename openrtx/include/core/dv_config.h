/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DV_CONFIG_H
#define DV_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * DMR repeater TX timing when unset, ms. On a duplex hotspot 40 and
 * 60 (0) put the call on its slot, 30 does not: the middle, 50.
 */
#define DMR_RPT_TIMING_DEFAULT_MS 50
/* dmrConfig_t.ts_gate: the last value that keys the amplifier */
#define DMR_TS_GATE_MAX 30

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
    uint8_t  nxdn_96;     /* NXDN bit 6: 12.5 kHz; DMR flags */
    uint8_t  _pad[2];
    uint32_t dpmr_own;    /* 24 bits used */
    uint32_t dpmr_called;
    uint8_t  ysf_rx_dgid; /* 0 = receive every DG-ID */
    uint8_t  ysf_tx_dgid;
    uint8_t  ysf_narrow;  /* 0 = wide +/-2700 Hz, 1 = narrow */
    uint8_t  ysf_dt;      /* 0 V/D-1, 1 Data FR, 2 DN, 3 VW */
    char     ysf_dest[10];
    char     ysf_src[10];
    char     ysf_down[10];
    char     ysf_up[10];
}
__attribute__((packed)) dvConfig_t;

#define DMR_CONTACT_MAX     32
#define DMR_LIST_MAX        8
#define DMR_NAME_SIZE       12
#define DMR_ID_MAX          16777215ul
#define DMR_CONTACT_PRIVATE 0x80000000ul /* in dmrEntry_t.id */

/**
 * A DMR contact: a talkgroup, or a private ID with the flag above.
 * id 0 marks an empty slot.
 */
typedef struct
{
    uint32_t id;
    char     name[DMR_NAME_SIZE];
}
__attribute__((packed)) dmrEntry_t;

/**
 * A DMR receive list: mask bits select talkgroups in contacts[].
 */
typedef struct
{
    char     name[DMR_NAME_SIZE];
    uint32_t mask;
}
__attribute__((packed)) dmrRxList_t;

/**
 * DMR settings shared by every channel.
 */
typedef struct
{
    uint32_t     my_id;     /* own radio ID, the source of each call */
    uint8_t      moni_cc;   /* 1: receive any colour code */
    uint8_t      moni_tg;   /* 1: receive any talkgroup or private call */
    uint8_t      rpt_timing; /* repeater TX timing: 0 default, else (v-1)*5 ms */
    uint8_t      ts_gate;   /* PA off in the other slot (repeater): 1..30
                             * on, air delay (v-1)*2 ms; else off */
    dmrEntry_t contacts[DMR_CONTACT_MAX];
    dmrRxList_t  lists[DMR_LIST_MAX];
}
__attribute__((packed)) dmrConfig_t;

/**
 * \brief Fill the DMR settings used until the operator changes them.
 */
void dmr_config_defaults(dmrConfig_t *cfg);

/**
 * \brief Name of the contact matching a received ID, or NULL.
 *
 * @param contacts: DMR_CONTACT_MAX entries, may be NULL.
 * @param id: 24-bit ID.
 * @param priv: true to look for a private ID, false for a talkgroup.
 */
const char *dmr_contact_name(const dmrEntry_t *contacts, uint32_t id,
                             bool priv);

/**
 * \brief Read the saved DMR settings.
 *
 * @return 0 on success, -1 when this platform does not store them.
 */
int nvm_readDmrConfig(dmrConfig_t *cfg);

/**
 * \brief Write the DMR settings.
 *
 * @return 0 on success, -1 on failure.
 */
int nvm_writeDmrConfig(const dmrConfig_t *cfg);

/**
 * \brief Fill addresses used until the operator changes them.
 *
 * D-STAR fields are space padded to 8 characters. callsign may be NULL.
 */
void dv_config_defaults(dvConfig_t *cfg, const char *callsign);

/**
 * \brief Make a space-padded text field read the same everywhere.
 *
 * The lists print such a field up to its first NUL, the editor showed
 * every byte: "\0hm" read as empty in the list and "hm" in the editor.
 * Everything from the first NUL on, and any byte that is not printable
 * ASCII, becomes a space.
 *
 * @param s: the field, not NUL terminated.
 * @param n: its size.
 * @return true when the field changed.
 */
bool dv_text_clean(char *s, size_t n);

/**
 * \brief dv_text_clean on every padded text field of a configuration.
 * @return true when one changed.
 */
bool dv_config_clean(dvConfig_t *cfg);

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
