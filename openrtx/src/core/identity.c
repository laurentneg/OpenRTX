/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <string.h>
#include "core/identity.h"

_Static_assert(sizeof(identity_t) == 48, "identity_t is 48 bytes");
_Static_assert(sizeof(identityTable_t) == 388, "identity table is 388 bytes");

/* Text field set: not empty and not only spaces. */
static bool textSet(const char *s, size_t len)
{
    for (size_t i = 0; i < len && s[i] != '\0'; i++)
        if (s[i] != ' ')
            return true;
    return false;
}

/* Copy a NUL or space padded field, padded with spaces. */
static void padCopy(char *dst, size_t dlen, const char *src, size_t slen)
{
    size_t n = 0;

    while (n < slen && n < dlen && src[n] != '\0') {
        dst[n] = src[n];
        n++;
    }
    while (n < dlen)
        dst[n++] = ' ';
}

bool identity_migrate(identityTable_t *t, const char *callsign,
                      const dvConfig_t *dv, uint32_t dmr_id)
{
    identity_t *id = &t->ids[0];

    if (t->flags & IDENTITY_TABLE_VALID) {
        identity_t *d;
        bool        filled = false;

        identity_sanitize(t);
        /*
         * The settings no longer edit a global callsign or DMR ID: a
         * default identity without one takes them, so nothing is lost.
         */
        d = &t->ids[(t->def < IDENTITY_MAX) ? t->def : 0];
        if (!textSet(d->callsign, IDENTITY_CALL_LEN) && callsign != NULL &&
            callsign[0] != '\0') {
            memset(d->callsign, 0, IDENTITY_CALL_LEN);
            strncpy(d->callsign, callsign, IDENTITY_CALL_LEN);
            filled = true;
        }
        if (d->dmr_id == 0 && (dmr_id & DMR_ID_MAX) != 0) {
            d->dmr_id = dmr_id & DMR_ID_MAX;
            filled = true;
        }
        return filled;
    }

    memset(t->ids, 0, sizeof(t->ids));
    memcpy(id->label, "Default", 7);
    if (callsign != NULL)
        strncpy(id->callsign, callsign, IDENTITY_CALL_LEN);
    if (dv != NULL) {
        memcpy(id->dstar_sfx, dv->dstar_sfx, IDENTITY_SFX_LEN);
        id->nxdn_src = dv->nxdn_src;
        id->dpmr_own = dv->dpmr_own & 0xFFFFFFu;
    } else {
        memset(id->dstar_sfx, ' ', IDENTITY_SFX_LEN);
    }
    id->dmr_id = dmr_id & DMR_ID_MAX;
    id->used = 1;
    t->def = 0;
    t->flags = IDENTITY_TABLE_VALID;
    memset(t->_spare, 0, sizeof(t->_spare));
    return true;
}

void identity_sanitize(identityTable_t *t)
{
    for (uint8_t i = 0; i < IDENTITY_MAX; i++)
        if (t->ids[i].used != 1)
            memset(&t->ids[i], 0, sizeof(t->ids[i]));

    if (t->def >= IDENTITY_MAX || !t->ids[t->def].used) {
        t->def = 0;
        for (uint8_t i = 0; i < IDENTITY_MAX; i++) {
            if (t->ids[i].used) {
                t->def = i;
                break;
            }
        }
    }

    /* Never without an identity. */
    if (!t->ids[t->def].used) {
        memset(&t->ids[t->def], 0, sizeof(t->ids[t->def]));
        memcpy(t->ids[t->def].label, "Default", 7);
        memset(t->ids[t->def].dstar_sfx, ' ', IDENTITY_SFX_LEN);
        t->ids[t->def].used = 1;
    }
}

uint8_t identity_index(const identityTable_t *t, uint8_t ch_identity)
{
    if (ch_identity >= 1 && ch_identity <= IDENTITY_MAX &&
        t->ids[ch_identity - 1].used)
        return (uint8_t)(ch_identity - 1);

    return (t->def < IDENTITY_MAX) ? t->def : 0;
}

void identity_resolve(const identityTable_t *t, uint8_t ch_identity,
                      identity_t *out)
{
    const identity_t *def = &t->ids[(t->def < IDENTITY_MAX) ? t->def : 0];
    const identity_t *id = &t->ids[identity_index(t, ch_identity)];

    *out = *id;
    if (!textSet(id->callsign, IDENTITY_CALL_LEN))
        memcpy(out->callsign, def->callsign, IDENTITY_CALL_LEN);
    if (!textSet(id->dstar_sfx, IDENTITY_SFX_LEN))
        memcpy(out->dstar_sfx, def->dstar_sfx, IDENTITY_SFX_LEN);
    if (id->dmr_id == 0)
        out->dmr_id = def->dmr_id;
    if (id->nxdn_src == 0)
        out->nxdn_src = def->nxdn_src;
    if (id->dpmr_own == 0)
        out->dpmr_own = def->dpmr_own;
    if (id->tetra_issi == 0)
        out->tetra_issi = def->tetra_issi;
}

void identity_applyDv(dvConfig_t *dv, const identity_t *id, bool dmr)
{
    /*
     * The NXDN source and the dPMR own ID are the identity's, always:
     * the channel's old nxdn_src and dpmr_own are no longer read. An
     * identity without one has the default identity's (identity_resolve),
     * and 0 when the default has none either.
     */
    dv->nxdn_src = id->nxdn_src;
    if (dmr) {
        if (id->dmr_id != 0)
            dv->dpmr_own = id->dmr_id & DMR_ID_MAX;
    } else {
        dv->dpmr_own = id->dpmr_own & 0xFFFFFFu;
    }

    if (textSet(id->callsign, IDENTITY_CALL_LEN)) {
        padCopy(dv->dstar_my, sizeof(dv->dstar_my), id->callsign,
                IDENTITY_CALL_LEN);
        padCopy(dv->ysf_src, sizeof(dv->ysf_src), id->callsign,
                IDENTITY_CALL_LEN);
    }
    if (textSet(id->dstar_sfx, IDENTITY_SFX_LEN))
        padCopy(dv->dstar_sfx, sizeof(dv->dstar_sfx), id->dstar_sfx,
                IDENTITY_SFX_LEN);
}

uint8_t identity_count(const identityTable_t *t)
{
    uint8_t n = 0;

    for (uint8_t i = 0; i < IDENTITY_MAX; i++)
        if (t->ids[i].used)
            n++;
    return n;
}

void identity_label(const identity_t *id, char *buf, size_t len)
{
    size_t n = 0;

    if (len == 0)
        return;
    while (n < IDENTITY_LABEL_LEN && n + 1 < len && id->label[n] != '\0') {
        buf[n] = id->label[n];
        n++;
    }
    while (n > 0 && buf[n - 1] == ' ')
        n--;
    buf[n] = '\0';
}

__attribute__((weak))
int nvm_readIdentities(identityTable_t *t)
{
    (void) t;
    return -1;
}

__attribute__((weak))
int nvm_writeIdentities(const identityTable_t *t)
{
    (void) t;
    return 0;
}
