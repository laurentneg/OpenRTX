/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <tetra/tetra.h>
#include "interfaces/delays.h"
#include "protocols/TETRA/TetraSpeech.h"
#include "protocols/TETRA/TetraStatus.h"

/* A call is shown this long after its last activity, if no release is seen */
#define CALL_TIMEOUT_MS 10000
#define VOICE_TIMEOUT_MS 1000

static pthread_mutex_t statusMutex = PTHREAD_MUTEX_INITIALIZER;
static struct tetraStatus status; /* Under statusMutex */
static long long lastCall;        /* Tick of the last call activity */
static long long lastVoice;       /* Tick of the last traffic slot */
static struct tetraSlots slots;   /* Under statusMutex */
static bool announced; /* A call without a marker, its traffic to come */
/* Receive filter of the channel, rtx thread only */
static const uint32_t *filterGroups;
static unsigned filterNgroups;
static uint32_t filterIssi;
static bool filterAll = true;

void tetraStatus_setFilter(bool all, uint32_t issi, const uint32_t *groups,
                           unsigned ngroups)
{
    filterAll = all;
    filterIssi = issi;
    filterGroups = groups;
    filterNgroups = ngroups;
}

unsigned tetra_getOthers(struct tetraSlotCall out[TETRA_SLOTS_OTHERS])
{
    pthread_mutex_lock(&statusMutex);
    unsigned n = 0;
    if (status.sync && !status.dmo)
        n = tetraSlots_others(&slots, getTick(), out);
    pthread_mutex_unlock(&statusMutex);
    return n;
}

void tetra_getStatus(struct tetraStatus *out)
{
    pthread_mutex_lock(&statusMutex);
    long long now = getTick();
    status.call = status.call && (now - lastCall < CALL_TIMEOUT_MS);
    status.voice = status.call && (now - lastVoice < VOICE_TIMEOUT_MS);
    status.tn = status.dmo ? 0 : tetraSlots_shown(&slots, now);
    *out = status;
    pthread_mutex_unlock(&statusMutex);
}

/**
 * Copy UTF-8 text as printable ASCII: other characters become '?'.
 */
static void toAscii(char *dst, size_t len, const char *src)
{
    size_t n = 0;
    while (*src != '\0' && n + 1 < len) {
        unsigned char c = (unsigned char)*src++;
        if (c >= 0x80) {
            /* Skip the continuation bytes of a multi-byte character */
            while (((unsigned char)*src & 0xc0) == 0x80)
                src++;
            c = '?';
        } else if (c < 0x20) {
            c = ' ';
        }
        dst[n++] = (char)c;
    }
    dst[n] = '\0';
}

static void onSds(const struct tetra_sds *s)
{
    char text[160];

    text[0] = '\0';
    if (s->type == TETRA_SDS_STATUS) {
        snprintf(text, sizeof(text), "Status %u", s->status);
    } else if (s->type == TETRA_SDS_UDD4) {
        struct tetra_sds_text t;
        if (tetra_sds_parse_text(s, &t) == 0
            && tetra_sds_text_utf8(&t, text, sizeof(text)) < 0)
            text[0] = '\0';
    }
    if (text[0] == '\0')
        return; /* Location reports and binary data are not shown */

    toAscii(status.sds, sizeof(status.sds), text);
    status.sdsSrc = s->src_ssi;
    status.sdsTime = getTick();
}

static void onCall(const struct tetra_call *c)
{
    switch (c->what) {
        case TETRA_CALL_RELEASE:
            status.call = false;
            status.talker = 0;
            return;
        case TETRA_CALL_TX_CEASED:
            status.talker = 0;
            break;
        case TETRA_CALL_ALERT:
        case TETRA_CALL_PROCEEDING:
            return;
        default:
            if (c->src_ssi != 0)
                status.talker = c->src_ssi;
            break;
    }
    /* A new call identifier replaces the shown call */
    if (!status.call || c->call_id != status.callId) {
        status.callDst = 0;
        status.callEncrypted = false;
    }
    status.call = true;
    status.callId = c->call_id;
    if (c->dst_ssi != 0) {
        status.callDst = c->dst_ssi;
        status.callGroup = c->group;
    }
    status.callEncrypted |= c->encrypted;
    lastCall = getTick();
}

/**
 * The channel's filter, as libtetra applies it (tmo_addressed()).
 */
static bool ours(uint32_t ssi)
{
    if (ssi == 0)
        return false;
    if (filterIssi != 0 && ssi == filterIssi)
        return true;
    for (unsigned i = 0; i < filterNgroups; i++) {
        if (filterGroups[i] == ssi)
            return true;
    }
    return false;
}

/**
 * libtetra's entry for the call of a traffic slot, NULL if it has none.
 */
static const struct tetra_tmo_call_state *
trafficCall(const struct tetra_tmo_rx *rx, const struct tetra_traffic *t)
{
    for (unsigned i = 0; i < TETRA_TMO_MAX_CALLS; i++) {
        const struct tetra_tmo_call_state *c = &rx->calls[i];
        if (c->used && c->call_id == t->call_id
            && c->usage_marker == t->usage_marker)
            return c;
    }
    return NULL;
}

/**
 * The timeslot a downlink message is about because it came on it: its own
 * (assigned) channel, not a control channel, which speaks for all of them.
 *
 * @param assigned: timeslots allocated to the call, 0 if not known.
 * @return 1 to 4, 0 if none.
 */
static uint8_t ownSlot(const struct tetra_tmo_rx *rx,
                       const struct tetra_event *ev, uint8_t assigned,
                       long long now)
{
    const uint8_t tn = ev->time.tn;
    if (rx == NULL || ev->uplink || tn < 1 || tn > 4)
        return 0;
    if (assigned != 0 && !(assigned & (1u << (tn - 1))))
        return 0;
    /* Downlink usage (AACH): 1 assigned control, 4 to 63 traffic */
    const uint8_t um = rx->dl_um[tn - 1];
    if (um == 1 || (um >= 4 && um < 64))
        return tn;
    /* Not decoded, or frame 18, which has none */
    return (um >= 0xfe && tetraSlots_busy(&slots, tn, now)) ? tn : 0;
}

/**
 * Call message: to the timeslots, and to the call shown if it is about it.
 */
static void onTmoCall(const struct tetra_tmo_rx *rx,
                      const struct tetra_event *ev)
{
    const struct tetra_call *c = &ev->u.call;
    const long long now = getTick();
    const uint8_t shown = tetraSlots_shown(&slots, now);
    const bool mine = filterAll || c->addressed;
    const bool ends = c->what == TETRA_CALL_RELEASE
                   || c->what == TETRA_CALL_TX_CEASED;
    uint8_t own = ownSlot(rx, ev, c->timeslots, now);

    if (c->what == TETRA_CALL_ALERT || c->what == TETRA_CALL_PROCEEDING)
        return; /* Between the caller and the network */

    /*
     * A call without a usage marker, while the only traffic is that of a
     * call nobody has named: taken for it. With a marker, libtetra knows
     * the traffic of the call.
     */
    if (own == 0 && !ends && mine && c->usage_marker == 0 && shown != 0
        && slots.slot[shown - 1].call.callId == 0) {
        struct tetraSlotCall busy[TETRA_SLOTS_OTHERS];
        if (tetraSlots_others(&slots, now, busy) == 0)
            own = shown;
    }

    if (ends) {
        tetraSlots_stop(&slots, c->call_id, c->what == TETRA_CALL_RELEASE);
    } else {
        const struct tetraSlotCall sc = { .tn = own,
                                          .group = c->group,
                                          .encrypted = c->encrypted,
                                          .callId = c->call_id,
                                          .dst = c->dst_ssi,
                                          .talker = c->src_ssi };
        tetraSlots_call(&slots, &sc, now);
    }

    /*
     * While a timeslot is shown, other calls do not change what the screen
     * says of it
     */
    if (!mine
        || (status.call && shown != 0 && (ends || own != shown)
            && c->call_id != status.callId))
        return;
    onCall(c);
    announced = !ends && c->usage_marker == 0;
}

/**
 * Traffic slot of a trunked cell.
 *
 * @param call: libtetra's entry for its call, NULL if not known.
 * @param wanted: passes the channel's filter.
 */
static void onTmoTraffic(const struct tetra_traffic *t,
                         const struct tetra_tmo_call_state *call, bool wanted)
{
    const long long now = getTick();
    const uint8_t before = slots.shown;
    struct tetraSlotCall sc = { .tn = t->time.tn };
    if (call != NULL) {
        sc.callId = call->call_id;
        sc.dst = call->dst_ssi;
        sc.group = call->group;
        sc.talker = call->talker_ssi;
        sc.encrypted = call->encrypted;
    }

    bool shown = tetraSlots_traffic(&slots, &sc, t->usage_marker, wanted,
                                    tetraSpeech_following(), now);
    if (!wanted)
        return;
    if (shown) {
        /* Nobody named, just after a set-up without a marker: that call */
        if (slots.slot[sc.tn - 1].call.callId == 0 && status.call
            && announced) {
            const struct tetraSlotCall a = { .tn = sc.tn,
                                             .group = status.callGroup,
                                             .encrypted = status.callEncrypted,
                                             .callId = status.callId,
                                             .dst = status.callDst,
                                             .talker = status.talker };
            tetraSlots_call(&slots, &a, now);
        }
        announced = false;

        sc = slots.slot[sc.tn - 1].call;
        if (!status.call || sc.callId != status.callId
            || (sc.callId == 0 && before != sc.tn)) {
            status.callDst = 0;
            status.callEncrypted = false;
        }
        status.callId = sc.callId;
        status.talker = sc.talker;
        if (sc.dst != 0) {
            status.callDst = sc.dst;
            status.callGroup = sc.group;
        }
        status.callEncrypted |= sc.encrypted;
    }
    status.call = true;
    lastCall = lastVoice = now;
}

void tetraStatus_onEvent(void *user, const struct tetra_event *ev)
{
    /* The trunked receiver, NULL for the direct mode one */
    const struct tetra_tmo_rx *rx = user;
    const struct tetra_tmo_call_state *call = NULL;
    const bool dmo = ev->mode == TETRA_MODE_DMO;
    bool wanted = true;

    /*
     * libtetra passes every call on, for the other timeslots on the screen;
     * only those of the channel's filter are played.
     */
    if (ev->type == TETRA_EV_TRAFFIC && !dmo) {
        if (rx != NULL && !ev->uplink)
            call = trafficCall(rx, &ev->u.traffic);
        wanted = filterAll || (call != NULL && ours(call->dst_ssi));
    }

    /* Speech first, outside the status lock */
    if (ev->type == TETRA_EV_TRAFFIC && wanted)
        tetraSpeech_traffic(&ev->u.traffic);

    pthread_mutex_lock(&statusMutex);
    switch (ev->type) {
        case TETRA_EV_SYNC:
            /* Not the other mode's receiver giving up */
            if (!ev->u.sync.locked && status.dmo != dmo)
                break;
            status.sync = ev->u.sync.locked;
            status.dmo = status.sync && dmo;
            status.relay = 0;
            status.dmoMni = 0;
            status.talker = 0;
            status.call = false;
            break;

        case TETRA_EV_PRESENCE:
            status.relay = ev->u.presence.comm;
            status.relayAddr = ev->u.presence.relay_addr;
            status.dmoMni = ev->u.presence.mni;
            break;

        case TETRA_EV_CELL: {
            const struct tetra_cell *c = ev->u.cell;
            status.cell = true;
            status.mcc = c->mcc;
            status.mnc = c->mnc;
            status.colourCode = c->colour_code;
            if (c->have_sysinfo) {
                status.sysinfo = true;
                status.la = c->location_area;
                status.dlFreq = c->dl_freq_hz;
                status.airEncryption = c->air_encryption;
            }
            break;
        }

        case TETRA_EV_CALL:
            if (dmo) {
                status.relay = ev->u.call.comm;
                status.relayAddr = ev->u.call.relay_addr;
                status.dmoMni = ev->u.call.mni;
            }
            if (dmo || ev->uplink) {
                if (dmo || filterAll || ev->u.call.addressed)
                    onCall(&ev->u.call);
            } else {
                onTmoCall(rx, ev);
            }
            break;

        case TETRA_EV_PDU:
            /* Encrypted signalling of a timeslot's own call */
            if (!dmo && ev->u.pdu.encrypted) {
                long long now = getTick();
                tetraSlots_encrypted(&slots, ownSlot(rx, ev, 0, now), now);
            }
            break;

        case TETRA_EV_TRAFFIC: {
            if (!dmo && !ev->uplink) {
                onTmoTraffic(&ev->u.traffic, call, wanted);
                break;
            }
            if (!wanted)
                break;
            const struct tetra_traffic *t = &ev->u.traffic;
            if (t->talker_ssi != 0)
                status.talker = t->talker_ssi;
            status.callEncrypted |= t->encrypted;
            if (!status.call)
                status.callId = t->call_id;
            status.call = true;
            lastCall = lastVoice = getTick();
            break;
        }

        case TETRA_EV_SDS:
            if (dmo || filterAll || ev->u.sds.addressed)
                onSds(&ev->u.sds);
            break;

        default:
            break;
    }
    pthread_mutex_unlock(&statusMutex);
}

void tetraStatus_reset(void)
{
    pthread_mutex_lock(&statusMutex);
    memset(&status, 0, sizeof(status));
    tetraSlots_reset(&slots);
    announced = false;
    pthread_mutex_unlock(&statusMutex);
}

void tetraStatus_lostSync(bool overrun)
{
    pthread_mutex_lock(&statusMutex);
    if (!status.dmo || overrun)
        status.sync = status.dmo = false;
    status.resyncs++;
    if (overrun)
        status.overruns++;
    pthread_mutex_unlock(&statusMutex);
}

void tetraStatus_setDemod(unsigned phaseErr, int carrierHz)
{
    pthread_mutex_lock(&statusMutex);
    status.phaseErr = phaseErr;
    status.carrierHz = carrierHz;
    pthread_mutex_unlock(&statusMutex);
}

bool tetraStatus_sync(void)
{
    pthread_mutex_lock(&statusMutex);
    bool sync = status.sync;
    pthread_mutex_unlock(&statusMutex);
    return sync;
}
