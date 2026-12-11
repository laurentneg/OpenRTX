/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef IDENTITY_H
#define IDENTITY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "core/dv_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Named identities: what the radio sends as its own address in each
 * digital mode. Each channel picks one (channel_t.identity: 0 follows the
 * default identity, 1..IDENTITY_MAX is a given one). A field left empty
 * in an identity is taken from the default identity.
 *
 * When a mode transmits, its source address comes from, in order:
 * - the channel itself when it sets one (NXDN source, dPMR own ID, not 0);
 * - the identity of the channel;
 * - the default identity.
 *
 * The callsign is used for D-STAR (MY, 8 characters), C4FM (source,
 * 10 characters) and M17 (source, 9 characters), then the callsign of
 * the settings when no identity has one. TETRA keeps the ISSI of the
 * channel: its code is left as it is.
 */

#define IDENTITY_MAX       8
#define IDENTITY_LABEL_LEN 12
#define IDENTITY_CALL_LEN  10
#define IDENTITY_SFX_LEN   4

/** identityTable_t.flags: the identities were set up (migration done). */
#define IDENTITY_TABLE_VALID 0x01

typedef struct
{
    char     label[IDENTITY_LABEL_LEN];   /**< Not NUL terminated when full */
    char     callsign[IDENTITY_CALL_LEN]; /**< D-STAR MY, C4FM source      */
    char     dstar_sfx[IDENTITY_SFX_LEN]; /**< D-STAR MY suffix            */
    uint8_t  used;                        /**< 1 when the slot is in use   */
    uint8_t  _spare0;
    uint32_t dmr_id;                      /**< DMR radio ID, 24 bits       */
    uint16_t nxdn_src;                    /**< NXDN source unit ID         */
    uint16_t _spare1;
    uint32_t dpmr_own;                    /**< dPMR own ID, 24 bits        */
    uint32_t tetra_issi;                  /**< TETRA ISSI, stored only     */
    uint8_t  _spare2[4];
}
__attribute__((packed)) identity_t;       /* 48 bytes */

typedef struct
{
    identity_t ids[IDENTITY_MAX];
    uint8_t    def;                       /**< Default identity, 0-based */
    uint8_t    flags;                     /**< IDENTITY_TABLE_VALID      */
    uint8_t    _spare[2];
}
__attribute__((packed)) identityTable_t;  /* 388 bytes */

/**
 * \brief Make identity 1 "Default" from the global values, when the table
 * was never set up. In a valid table, a default identity without a
 * callsign or a DMR ID takes the global ones.
 *
 * @param t: identity table.
 * @param callsign: radio callsign (settings).
 * @param dv: global digital settings (D-STAR suffix, NXDN, dPMR).
 * @param dmr_id: DMR radio ID.
 * @return true when the table was migrated or filled in.
 */
bool identity_migrate(identityTable_t *t, const char *callsign,
                      const dvConfig_t *dv, uint32_t dmr_id);

/**
 * \brief Repair a table read from memory: default index, used slots.
 */
void identity_sanitize(identityTable_t *t);

/**
 * @return 0-based index of the identity a channel uses: its own when
 * ch_identity is 1..IDENTITY_MAX and that slot is used, else the default.
 */
uint8_t identity_index(const identityTable_t *t, uint8_t ch_identity);

/**
 * \brief The identity a channel transmits with, its empty fields filled
 * from the default identity.
 *
 * @param t: identity table.
 * @param ch_identity: channel_t.identity.
 * @param out: resolved identity.
 */
void identity_resolve(const identityTable_t *t, uint8_t ch_identity,
                      identity_t *out);

/**
 * \brief Put a resolved identity in the digital settings sent to the RTX.
 *
 * The NXDN source and the dPMR own ID always come from the identity,
 * whatever the channel holds; the DMR ID too, when the identity has one.
 *
 * @param dv: digital settings, already holding the channel values.
 * @param id: resolved identity.
 * @param dmr: true for a DMR channel, whose source is the DMR ID.
 */
void identity_applyDv(dvConfig_t *dv, const identity_t *id, bool dmr);

/**
 * @return number of used identities.
 */
uint8_t identity_count(const identityTable_t *t);

/**
 * \brief Label of an identity, NUL terminated.
 */
void identity_label(const identity_t *id, char *buf, size_t len);

/**
 * \brief Read the identity table from non-volatile memory.
 *
 * @return 0 on success, -1 when there is none (weak default).
 */
int nvm_readIdentities(identityTable_t *t);

/**
 * \brief Save the identity table (weak default: nothing is saved).
 */
int nvm_writeIdentities(const identityTable_t *t);

#ifdef __cplusplus
}
#endif

#endif /* IDENTITY_H */
