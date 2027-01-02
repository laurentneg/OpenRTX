/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <pthread.h>
#include <string.h>
#include "protocols/DMR/DmrStatus.h"

static pthread_mutex_t statusMutex = PTHREAD_MUTEX_INITIALIZER;
static struct dmrStatus status;
static volatile uint8_t slotFilter;
static volatile uint8_t ccFilter;

/* The channel's own timeslot (0 none): it goes first when both are busy */
static uint8_t prefSlot;
/* Until then, after a channel change, only it may be heard */
static long long prefUntil;
/*
 * The timeslot chosen on the keypad (0 none): heard and answered whatever
 * the filters (but the colour code), while it is the call heard
 */
static uint8_t forcedSlot;

/*
 * Every timeslot's call, the filters aside: a call is only told when it
 * starts or changes, so a filter opened in the middle of it (another channel
 * of the same repeater, on the other timeslot) finds it here
 */
static struct dmrStatusCall heard[3];

bool dmrStatus_wanted(const struct dmrCall *c);

/*
 * A timeslot may not become the call heard (statusMutex held): it is not
 * the channel's, and the channel's is busy with a call let through, or the
 * channel was just changed (its call not named yet)
 */
static bool prefBlocks(uint8_t si, long long now)
{
    if (prefSlot == 0 || si == 0 || si == prefSlot)
        return false;
    if (now < prefUntil)
        return true;
    const struct dmrStatusCall *h = &heard[prefSlot];
    return h->active && now - h->last < DMR_STATUS_BUSY_MS
           && dmrStatus_wanted(&h->call);
}

void dmr_getStatus(struct dmrStatus *out)
{
    pthread_mutex_lock(&statusMutex);
    *out = status;
    pthread_mutex_unlock(&statusMutex);
}

/** The call heard, if it is still: its slot index, else -1 */
static int focusSlot(const struct dmrStatus *s, long long now)
{
    if (s->focus == 0)
        return -1;
    int i = s->focus - 1;
    /*
     * The call heard keeps the speaker and the screen for the reply hold
     * after it (1 s at least, the hold off), whatever the other timeslot
     * does; an answer by the PTT restarts it
     */
    long long keep = (s->holdMs > DMR_STATUS_FOCUS_MIN_MS)
                         ? (long long)s->holdMs
                         : DMR_STATUS_FOCUS_MIN_MS;
    if (s->slot[i].active || now - s->focusLast < keep)
        return i;
    return -1;
}

const struct dmrStatusCall *dmr_shownCall(const struct dmrStatus *s,
                                          long long now)
{
    const struct dmrStatusCall *best = NULL;

    /* The call heard, and a moment after it */
    int f = focusSlot(s, now);
    if (f >= 0) {
        if (s->slot[f].active)
            return &s->slot[f];
        if (s->focusCall.start != 0 && !s->recentStopped)
            return &s->focusCall;
    }

    for (int i = 0; i < 3; i++) {
        const struct dmrStatusCall *c = &s->slot[i];
        if (c->active && (best == NULL || c->start > best->start))
            best = c;
    }
    if (best != NULL)
        return best;

    if (s->nRecent > 0 && !s->recentStopped
        && now - s->recent[0].last < DMR_STATUS_HANG_MS)
        return &s->recent[0];
    return NULL;
}

const struct dmrStatusCall *dmr_otherCall(const struct dmrStatus *s,
                                          long long now)
{
    const struct dmrStatusCall *shown = dmr_shownCall(s, now);

    if (shown == NULL)
        return NULL;
    for (int i = 0; i < 3; i++) {
        const struct dmrStatusCall *c = &s->slot[i];
        if (c->active && c != shown && c->call.slot != shown->call.slot)
            return c;
    }
    return NULL;
}

bool dmr_replyTarget(const struct dmrStatus *s, long long now,
                     struct dmrCall *out)
{
    if (s->holdMs == 0 || s->replyCall.start == 0 || s->recentStopped)
        return false;
    if (now - s->replyLast >= (long long)s->holdMs)
        return false;
    *out = s->replyCall.call;
    return true;
}

void dmrStatus_setHold(uint32_t ms)
{
    pthread_mutex_lock(&statusMutex);
    status.holdMs = ms;
    pthread_mutex_unlock(&statusMutex);
}

void dmrStatus_touchFocus(long long now)
{
    pthread_mutex_lock(&statusMutex);
    if (status.replyCall.start != 0)
        status.replyLast = now;
    if (status.focus != 0)
        status.focusLast = now;
    pthread_mutex_unlock(&statusMutex);
}

void dmrStatus_setAnswer(bool on, uint8_t flags, uint32_t tg)
{
    pthread_mutex_lock(&statusMutex);
    status.answerOn = on;
    status.answerFlags = flags;
    status.answerTg = tg;
    pthread_mutex_unlock(&statusMutex);
}

void dmrStatus_noRepeater(long long now)
{
    pthread_mutex_lock(&statusMutex);
    status.noRepeater = (now != 0) ? now : 1;
    pthread_mutex_unlock(&statusMutex);
}

bool dmrStatus_getAnswer(uint8_t *flags, uint32_t *tg, uint32_t *hz)
{
    pthread_mutex_lock(&statusMutex);
    bool on = status.answerOn;
    *flags = status.answerFlags;
    *tg = status.answerTg;
    *hz = status.tunedHz;
    pthread_mutex_unlock(&statusMutex);
    return on;
}

long long dmrStatus_noRepeaterTick(void)
{
    pthread_mutex_lock(&statusMutex);
    long long t = status.noRepeater;
    pthread_mutex_unlock(&statusMutex);
    return t;
}

static bool listed(const struct dmrCall *c);

/**
 * Follow the call heard (statusMutex held): a timeslot let through becomes
 * it when there is none, or the last one's hold is over.
 *
 * @param si: the slot index of a call let through, or of its voice.
 */
static void focusOn(uint8_t si, long long now)
{
    int f = focusSlot(&status, now);

    /* Left for the channel's timeslot: neither heard nor answered */
    if (f < 0 && prefBlocks(si, now))
        return;
    if (f < 0) {
        status.focus = (uint8_t)(si + 1);
        f = si;
    }
    if (f == si) {
        status.focusLast = now;
        if (status.slot[si].active || status.slot[si].start != 0)
            status.focusCall = status.slot[si];
    }

    /*
     * The call a PTT answers: one of the channel's, heard; the last one
     * keeps its place for the hold, unless it is the same timeslot
     */
    const struct dmrStatusCall *h = &status.slot[si];
    if (h->start == 0 || (!listed(&h->call) && si != forcedSlot))
        return;
    bool held = status.replyCall.start != 0
                && now - status.replyLast < (long long)status.holdMs;
    if (!held || status.replyCall.call.slot == h->call.slot) {
        status.replyCall = *h;
        status.replyLast = now;
    }
}

/* A call stopped on the keypad, by timeslot (0 for a single transmitter):
 * hidden and silent until it ends */
static bool stopped[3];

/*
 * The timeslot chosen on the keypad is let go once it is no longer the
 * call heard (its hold over); a filter that leaves it out hides it
 * (statusMutex held)
 */
static void forcedExpire(long long now)
{
    if (forcedSlot == 0 || focusSlot(&status, now) == forcedSlot)
        return;
    uint8_t o = forcedSlot;
    forcedSlot = 0;
    if (!dmrStatus_wanted(&status.slot[o].call))
        status.slot[o].active = false;
}

/* A timeslot busy with a call of the colour code received */
static bool busy(uint8_t si, long long now)
{
    const struct dmrStatusCall *h = &heard[si];
    uint8_t cc = ccFilter;

    return h->active && now - h->last < DMR_STATUS_BUSY_MS && !stopped[si]
           && (cc == 0 || h->call.colourCode == cc - 1);
}

uint8_t dmrStatus_switchSlot(long long now)
{
    uint8_t to = 0;

    pthread_mutex_lock(&statusMutex);
    forcedExpire(now);
    int f = focusSlot(&status, now);
    uint8_t cur = (f == 1 || f == 2) ? (uint8_t)f : 0;
    if (cur == 0 && (slotFilter == DMR_SLOTS_1 || slotFilter == DMR_SLOTS_2))
        cur = slotFilter;
    if (cur == 0)
        cur = prefSlot;
    if (cur != 0) {
        if (busy((uint8_t)(3 - cur), now))
            to = (uint8_t)(3 - cur);
    } else if (busy(1, now)) {
        to = 1;
    } else if (busy(2, now)) {
        to = 2;
    }
    if (to != 0) {
        forcedSlot = to;
        struct dmrStatusCall *s = &status.slot[to];
        if (!s->active)
            *s = heard[to];
        status.focus = (uint8_t)(to + 1);
        status.focusLast = now;
        status.focusCall = *s;
        /* Answered by the PTT, whatever its talkgroup: it was chosen */
        status.replyCall = *s;
        status.replyLast = now;
        status.recentStopped = false;
    }
    pthread_mutex_unlock(&statusMutex);
    return to;
}

void dmrStatus_newChannel(uint8_t slot, long long now)
{
    pthread_mutex_lock(&statusMutex);
    forcedSlot = 0;
    /* Nothing held from the last channel: neither speaker nor reply */
    status.focus = 0;
    memset(&status.focusCall, 0, sizeof(status.focusCall));
    memset(&status.replyCall, 0, sizeof(status.replyCall));
    status.replyLast = 0;
    prefSlot = (slot == DMR_SLOTS_1 || slot == DMR_SLOTS_2) ? slot : 0;
    prefUntil = (prefSlot != 0) ? now + DMR_STATUS_PREF_MS : 0;
    pthread_mutex_unlock(&statusMutex);
}

void dmrStatus_reset(uint32_t freq)
{
    pthread_mutex_lock(&statusMutex);
    struct dmrStatusCall recent[DMR_STATUS_RECENT];
    uint8_t nRecent = status.nRecent;
    uint32_t holdMs = status.holdMs;
    long long noRepeater = status.noRepeater;
    memcpy(recent, status.recent, sizeof(recent));
    memset(&status, 0, sizeof(status));
    status.holdMs = holdMs;
    status.noRepeater = noRepeater;
    /* The recent calls stay: they are history */
    memcpy(status.recent, recent, sizeof(recent));
    status.nRecent = nRecent;
    status.tunedHz = freq;
    /* The last one is another signal's: not shown as if it had just ended */
    status.recentStopped = true;
    memset(stopped, 0, sizeof(stopped));
    memset(heard, 0, sizeof(heard));
    /* Set again by dmrStatus_newChannel */
    prefSlot = 0;
    forcedSlot = 0;
    prefUntil = 0;
    pthread_mutex_unlock(&statusMutex);
}

/* Talkgroups received (the channel's RX list), unless any is taken */
static bool tgAny = true;
static uint32_t tgList[32];
static uint8_t tgCount;
static uint32_t ownId;

void dmrStatus_setTalkgroups(bool any, const uint32_t *tgs, uint8_t n,
                             uint32_t own)
{
    if (n > sizeof(tgList) / sizeof(tgList[0]))
        n = sizeof(tgList) / sizeof(tgList[0]);
    pthread_mutex_lock(&statusMutex);
    tgAny = any || tgs == NULL;
    tgCount = (tgs == NULL) ? 0 : n;
    if (tgCount != 0)
        memcpy(tgList, tgs, tgCount * sizeof(tgList[0]));
    ownId = own & 0xFFFFFFu;
    pthread_mutex_unlock(&statusMutex);
}

void dmrStatus_setFilter(uint8_t slots, uint8_t colourCode)
{
    slotFilter = (slots <= DMR_SLOTS_2) ? slots : DMR_SLOTS_BOTH;
    ccFilter = (colourCode <= 16) ? colourCode : 0;
}

bool dmrStatus_wanted(const struct dmrCall *c)
{
    uint8_t slots = slotFilter;
    uint8_t cc = ccFilter;

    bool forced = forcedSlot != 0 && c->slot == forcedSlot;

    /* A single transmitter has no timeslot to filter on */
    if (!forced && slots != DMR_SLOTS_BOTH && c->slot != 0 && c->slot != slots)
        return false;
    if (cc != 0 && c->colourCode != cc - 1)
        return false;
    if (tgAny || forced)
        return true;
    /* Until the link control names it, a call is not known to be ours */
    if (!c->ids)
        return false;
    if (!c->group)
        return ownId != 0 && c->dst == ownId;
    for (uint8_t i = 0; i < tgCount; i++)
        if (tgList[i] == c->dst)
            return true;
    return false;
}

/** One of the channel's calls: its talkgroup or RX list, or to this radio */
static bool listed(const struct dmrCall *c)
{
    if (!c->ids)
        return false;
    if (!c->group)
        return ownId != 0 && c->dst == ownId;
    for (uint8_t i = 0; i < tgCount; i++)
        if (tgList[i] == c->dst)
            return true;
    return false;
}

bool dmrStatus_busySlot(uint8_t slot, long long now, struct dmrCall *out)
{
    bool found = false;

    pthread_mutex_lock(&statusMutex);
    for (uint8_t i = 1; i <= 2 && !found; i++) {
        const struct dmrStatusCall *h = &heard[i];
        if (i == slot || !h->active
            || now - h->last >= DMR_STATUS_BUSY_MS)
            continue;
        /* Another colour code is another system, not the other slot */
        if (ccFilter != 0 && h->call.colourCode != ccFilter - 1)
            continue;
        *out = h->call;
        found = true;
    }
    pthread_mutex_unlock(&statusMutex);
    return found;
}

bool dmrStatus_listed(const struct dmrCall *c)
{
    pthread_mutex_lock(&statusMutex);
    bool l = listed(c);
    pthread_mutex_unlock(&statusMutex);
    return l;
}

uint8_t dmrStatus_refilter(void)
{
    uint8_t shown = 0;

    pthread_mutex_lock(&statusMutex);
    for (int i = 0; i < 3; i++) {
        struct dmrStatusCall *s = &status.slot[i];
        const struct dmrStatusCall *h = &heard[i];

        if (!h->active || stopped[i] || !dmrStatus_wanted(&h->call)) {
            s->active = false;
        } else if (!s->active) {
            *s = *h;
            shown |= (uint8_t)(1u << i);
        }
    }
    /* The timeslot heard left out now (the other one asked): forgotten */
    if (status.focus > 1 && slotFilter != DMR_SLOTS_BOTH
        && status.focus - 1 != slotFilter)
        status.focus = 0;
    /* Nor is a call just ended shown, if it is not let through any more */
    if (status.nRecent > 0 && !dmrStatus_wanted(&status.recent[0].call))
        status.recentStopped = true;
    pthread_mutex_unlock(&statusMutex);

    return shown;
}

/** Keep a timeslot's call as it is heard, whether or not it is shown */
static void hear(const struct dmrCall *c, enum dmrCallWhat what, long long now)
{
    struct dmrStatusCall *h = &heard[c->slot <= 2 ? c->slot : 0];

    if (what == DMR_CALL_START || !h->active)
        h->start = now;
    h->call = *c;
    h->last = now;
    h->active = (what != DMR_CALL_END);
}

/** Add a call that ended to the recent ones, newest first */
static void addRecent(const struct dmrStatusCall *c)
{
    struct dmrStatusCall e = *c;

    e.active = false;
    /* The same call again (talk and pause) replaces its entry */
    for (uint8_t i = 0; i < status.nRecent; i++) {
        const struct dmrCall *o = &status.recent[i].call;
        if (o->ids && e.call.ids && o->dst == e.call.dst && o->src == e.call.src
            && o->group == e.call.group) {
            memmove(&status.recent[i], &status.recent[i + 1],
                    (status.nRecent - i - 1) * sizeof(status.recent[0]));
            status.nRecent--;
            break;
        }
    }
    if (status.nRecent == DMR_STATUS_RECENT)
        status.nRecent--;
    memmove(&status.recent[1], &status.recent[0],
            status.nRecent * sizeof(status.recent[0]));
    status.recent[0] = e;
    status.nRecent++;
    status.recentStopped = false;
}

bool dmrStatus_stopCall(long long now)
{
    pthread_mutex_lock(&statusMutex);
    bool heldShown = status.focus != 0
                     && dmr_shownCall(&status, now) == &status.focusCall;
    int best = focusSlot(&status, now);
    if (best >= 0 && !status.slot[best].active)
        best = -1;
    for (int i = 0; best < 0 && i < 3; i++) {
        const struct dmrStatusCall *c = &status.slot[i];
        if (c->active && (best < 0 || c->start > status.slot[best].start))
            best = i;
    }
    /* Stopped: neither heard nor answered any more */
    status.focus = 0;
    memset(&status.replyCall, 0, sizeof(status.replyCall));
    if (best >= 0) {
        struct dmrStatusCall *s = &status.slot[best];
        stopped[best] = true;
        s->last = now;
        s->active = false;
        addRecent(s);
        status.recentStopped = true;
    } else if (status.nRecent > 0 && !status.recentStopped
               && now - status.recent[0].last < DMR_STATUS_HANG_MS) {
        /* Ended, still shown (and its speech playing out): hidden */
        status.recentStopped = true;
        best = 0;
    }
    pthread_mutex_unlock(&statusMutex);
    return best >= 0 || heldShown;
}

bool dmrStatus_onEvent(const struct dmrEvent *ev, long long now)
{
    bool wanted = true;

    pthread_mutex_lock(&statusMutex);
    forcedExpire(now);
    switch (ev->type) {
        case DMR_EV_LOCK:
            status.locked = ev->u.lock.locked;
            status.sync = ev->u.lock.sync;
            if (!status.locked)
                status.ccKnown = false;
            break;

        case DMR_EV_CALL: {
            const struct dmrCall *c = &ev->u.call.call;
            struct dmrStatusCall *s = &status.slot[c->slot <= 2 ? c->slot : 0];
            status.ccKnown = true;
            status.colourCode = c->colourCode;
            hear(c, ev->u.call.what, now);
            wanted = dmrStatus_wanted(c);
            /* Stopped on the keypad: until it ends, or another starts */
            uint8_t si = (c->slot <= 2) ? c->slot : 0;
            if (stopped[si]) {
                if (ev->u.call.what == DMR_CALL_START) {
                    stopped[si] = false;
                } else {
                    if (ev->u.call.what == DMR_CALL_END)
                        stopped[si] = false;
                    wanted = false;
                    break;
                }
            }
            if (!wanted) {
                /* Hidden: forget it if it was shown before the filter */
                s->active = false;
                break;
            }
            switch (ev->u.call.what) {
                case DMR_CALL_START:
                    s->call = *c;
                    s->start = now;
                    s->last = now;
                    s->active = true;
                    break;
                case DMR_CALL_UPDATE:
                    if (!s->active)
                        s->start = now;
                    s->call = *c;
                    s->last = now;
                    s->active = true;
                    break;
                case DMR_CALL_END:
                    if (!s->active)
                        break;
                    s->call = *c;
                    s->last = now;
                    s->active = false;
                    addRecent(s);
                    break;
            }
            /* A call starting while another is heard waits for its end */
            if (ev->u.call.what != DMR_CALL_END
                || status.focus == (uint8_t)(si + 1))
                focusOn(si, now);
            break;
        }

        case DMR_EV_VOICE: {
            /* A call heard goes on while its voice does, filter or not */
            {
                uint8_t vs = ev->u.voice.slot;
                struct dmrStatusCall *hv = &heard[vs <= 2 ? vs : 0];
                if (hv->active)
                    hv->last = now;
            }
            /*
             * Played only if its call is shown. An unknown colour code
             * is the one heard last, and none heard yet is silence while
             * a colour code is asked. Without Moni TG the call must be
             * shown: named by its LC and taken by the filter, so a late
             * entry stays silent until the LC names an expected call.
             */
            uint8_t slots = slotFilter;
            uint8_t cc = ccFilter;
            uint8_t slot = ev->u.voice.slot;
            uint8_t si = (slot <= 2) ? slot : 0;
            uint8_t vcc = ev->u.voice.colourCode;
            if (vcc == 0xff && status.ccKnown)
                vcc = status.colourCode;
            if (slots != DMR_SLOTS_BOTH && slot != 0 && slot != slots
                && slot != forcedSlot)
                wanted = false;
            if (cc != 0 && vcc != cc - 1)
                wanted = false;
            if (!tgAny && !status.slot[si].active)
                wanted = false;
            if (stopped[si])
                wanted = false;
            /* The timeslot heard alone is played, for its hold after it */
            if (wanted) {
                int f = focusSlot(&status, now);
                if (f >= 0 && f != si)
                    wanted = false;
                else {
                    focusOn(si, now);
                    if (focusSlot(&status, now) != si)
                        wanted = false;
                }
            }
            break;
        }

        case DMR_EV_DATA:
            status.ccKnown = true;
            status.colourCode = ev->u.data.colourCode;
            status.lastData = now;
            status.lastDataType = ev->u.data.dataType;
            status.lastDataSlot = ev->u.data.slot;
            break;
    }
    pthread_mutex_unlock(&statusMutex);

    return wanted;
}

void dmrStatus_setDemod(float symbolError, bool inverted, uint32_t good,
                        uint32_t bad)
{
    pthread_mutex_lock(&statusMutex);
    float pct = symbolError * 100.0f;
    status.symbolError = (uint16_t)((pct > 999.0f) ? 999.0f : pct);
    status.inverted = inverted;
    status.goodBursts = good;
    status.badBursts = bad;
    pthread_mutex_unlock(&statusMutex);
}
