/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Host check of the TETRA calls shown per timeslot: a synthetic cell with
 * calls on several timeslots goes through libtetra and TetraStatus.c. Exits
 * with an error if the screen would say something else than expected.
 *
 *   cc -I openrtx/include -I <libtetra>/include
 *      tests/platform/c62_tetra_slots_host.c
 *      openrtx/src/protocols/TETRA/TetraStatus.c
 *      openrtx/src/protocols/TETRA/TetraSlots.c
 *      $(find <libtetra>/src -name '*.c' ! -path '*crypto*') -I <libtetra>/src -lm -lpthread
 */

#include <stdio.h>
#include <string.h>
#include <tetra/tetra.h>
#include <tetra/tetra_coding.h>
#include <tetra/tetra_tx.h>
#include "protocols/TETRA/TetraSpeech.h"
#include "protocols/TETRA/TetraStatus.h"

#define CARRIER 1500
#define CC 1

static long long clockMs;
static uint8_t follow;
static long long followLast = -100000;
static unsigned played[5];
static struct tetra_tmo_rx rx;
static int errors;

long long getTick(void)
{
    return clockMs;
}

/* The speaker, as TetraSpeech.c: the first timeslot heard keeps it */
void tetraSpeech_traffic(const struct tetra_traffic *t)
{
    if (t->encrypted || t->circuit_type != 0)
        return;
    if (follow != 0 && follow != t->time.tn && clockMs - followLast < 1000)
        return;
    follow = t->time.tn;
    followLast = clockMs;
    played[follow]++;
}

uint8_t tetraSpeech_following(void)
{
    return clockMs - followLast < 1000 ? follow : 0;
}

static void put(uint8_t *b, unsigned *pos, uint32_t v, unsigned n)
{
    while (n--)
        b[(*pos)++] = (v >> n) & 1;
}

struct tx {
    uint8_t marker; /* Traffic on this timeslot, 0 = none */
    int pdu;        /* 1: PDU to send in the next frame */
    uint8_t enc;
    uint32_t gssi, talker;
    uint16_t id;
    uint8_t allocTn, allocMarker;
};
static struct tx ts[5];
static struct tetra_time now = { .tn = 1, .fn = 1, .mn = 1 };

/* MAC-RESOURCE with D-SETUP (an allocation) or D-TX GRANTED */
static void resource(uint8_t *t1, unsigned n, const struct tx *x)
{
    unsigned pos = 0, li;
    bool setup = x->allocTn != 0;

    memset(t1, 0, n);
    put(t1, &pos, 0, 2);
    put(t1, &pos, 1, 1); /* fill bits */
    put(t1, &pos, 0, 1);
    put(t1, &pos, x->enc, 2);
    put(t1, &pos, 0, 1);
    li = pos;
    pos += 6;
    put(t1, &pos, setup ? 6 : 1, 3); /* SSI + usage marker, or SSI */
    put(t1, &pos, x->gssi, 24);
    if (setup)
        put(t1, &pos, x->allocMarker, 6);
    put(t1, &pos, 0, 2);
    put(t1, &pos, setup, 1);
    if (setup) {
        put(t1, &pos, 0, 2);
        put(t1, &pos, 8u >> (x->allocTn - 1), 4);
        put(t1, &pos, 3, 2);
        put(t1, &pos, 0, 2);
        put(t1, &pos, CARRIER, 12);
        put(t1, &pos, 0, 1);
        put(t1, &pos, 1, 2);
    }
    put(t1, &pos, 2, 4); /* BL-UDATA */
    put(t1, &pos, 2, 3); /* CMCE */
    put(t1, &pos, setup ? 7 : 11, 5);
    put(t1, &pos, x->id, 14);
    if (setup) {
        put(t1, &pos, 0, 6);
        put(t1, &pos, 1 << 2, 8); /* speech, point to multipoint */
        put(t1, &pos, 3, 2);      /* granted to another */
        put(t1, &pos, 0, 5);
        put(t1, &pos, 1, 1);
        put(t1, &pos, 0, 2);
    } else {
        put(t1, &pos, 3, 2);
        put(t1, &pos, 0, 3);
        put(t1, &pos, 1, 1);
        put(t1, &pos, 0, 1);
    }
    put(t1, &pos, 1, 1);
    put(t1, &pos, 1, 2);
    put(t1, &pos, x->talker, 24);
    put(t1, &pos, 0, 1);
    put(t1, &pos, 1, 1); /* first fill bit */
    unsigned oct = (pos + 7) / 8;
    put(t1, &li, oct, 6);
    if (oct * 8 + 16 <= n) {
        pos = oct * 8;
        put(t1, &pos, 1u << 12 | 2u << 3 << 0, 16); /* null PDU */
    }
}

static void sendSlot(void)
{
    const uint32_t sc = tetra_scramb_init(tetra_tmo_colour_code(901, 99, CC));
    struct tx *x = &ts[now.tn];
    uint8_t slot[510], bb[30], b1[216], b2[216], t5[432], t1[268];
    unsigned pos = 0;
    bool tch = x->marker != 0 && now.fn != 18;

    tetra_encode_aach(tch ? (uint16_t)(1u << 12 | x->marker << 6) : 0, sc, bb);
    if (now.fn == 18 && (now.mn + now.tn) % 4 == 3) {
        uint8_t s[60], sb[120];
        put(s, &pos, 1, 4);
        put(s, &pos, CC, 6);
        put(s, &pos, now.tn - 1u, 2);
        put(s, &pos, now.fn, 5);
        put(s, &pos, now.mn, 6);
        put(s, &pos, 0, 8);
        put(s, &pos, 901, 10);
        put(s, &pos, 99, 14);
        put(s, &pos, 0, 5);
        tetra_encode_sch(TETRA_SCH_S, s, tetra_scramb_init(0), sb);
        memset(t1, 0, sizeof(t1));
        pos = 0;
        put(t1, &pos, 2, 2);
        put(t1, &pos, 0, 2);
        put(t1, &pos, CARRIER, 12);
        put(t1, &pos, 4, 4);
        pos = 82;
        put(t1, &pos, 1, 14);
        put(t1, &pos, 0xffff, 16);
        put(t1, &pos, 0xd70, 12);
        tetra_encode_sch(TETRA_SCH_H, t1, sc, b2);
        tetra_tmo_build_sb(slot, sb, bb, b2);
    } else if (tch) {
        uint8_t a[TETRA_SPEECH_BITS] = { 0 };
        tetra_speech_encode_slot(a, a, t5);
        tetra_scramble(t5, 432, sc);
        if (x->pdu) { /* stolen half */
            resource(t1, 124, x);
            tetra_encode_sch(TETRA_SCH_H, t1, sc, b1);
            tetra_tmo_build_ndb(slot, b1, bb, t5 + 216, true);
            x->pdu = 0;
        } else {
            tetra_tmo_build_ndb(slot, t5, bb, t5 + 216, false);
        }
    } else if (x->pdu && now.fn != 18) {
        uint8_t f[432];
        resource(t1, 268, x);
        tetra_encode_sch(TETRA_SCH_F, t1, sc, f);
        tetra_tmo_build_ndb(slot, f, bb, f + 216, false);
        x->pdu = 0;
    } else {
        memset(t1, 0, sizeof(t1));
        put(t1, &pos, 1, 3);
        put(t1, &pos, 0, 4);
        put(t1, &pos, 2, 6);
        put(t1, &pos, 0, 3);
        put(t1, &pos, 1, 1);
        tetra_encode_sch(TETRA_SCH_H, t1, sc, b1);
        tetra_tmo_build_ndb(slot, b1, bb, b1, true);
    }
    tetra_tmo_push_bits(&rx, slot, 510);
}

static void run(unsigned slots)
{
    static unsigned rest;
    while (slots--) {
        sendSlot();
        rest += 850; /* 14.17 ms */
        clockMs += rest / 60;
        rest %= 60;
        if (++now.tn > 4) {
            now.tn = 1;
            if (++now.fn > 18) {
                now.fn = 1;
                now.mn = (uint8_t)(now.mn % 60 + 1);
            }
        }
    }
}

static void setup(uint8_t tn, uint8_t marker, uint16_t id, uint32_t gssi,
                  uint32_t talker)
{
    ts[1] = (struct tx){ .pdu = 1, .gssi = gssi, .talker = talker, .id = id,
                         .allocTn = tn, .allocMarker = marker };
    if (now.fn >= 17)
        run(8 + 4);
    run(4);
    ts[tn].marker = marker;
}

static void expect(const char *what, const char *want)
{
    struct tetraStatus st;
    struct tetraSlotCall o[TETRA_SLOTS_OTHERS];
    char got[200];
    tetra_getStatus(&st);
    int p = snprintf(got, sizeof(got), "%d TS%u %u>%u%s", st.call, st.tn,
                     (unsigned)st.talker, (unsigned)st.callDst,
                     st.callEncrypted ? " enc" : "");
    unsigned n = tetra_getOthers(o);
    for (unsigned i = 0; i < n; i++)
        p += snprintf(got + p, sizeof(got) - p, " | TS%u %u>%u%s", o[i].tn,
                      (unsigned)o[i].talker, (unsigned)o[i].dst,
                      o[i].encrypted ? " enc" : "");
    bool ok = strcmp(got, want) == 0;
    printf("%s %s\n   %s\n", ok ? "ok  " : "FAIL", what, got);
    if (!ok) {
        printf("   expected %s\n", want);
        errors++;
    }
}

static void start(bool all, const uint32_t *groups, unsigned n)
{
    struct tetra_rx_config cfg = { .cb = tetraStatus_onEvent, .user = &rx,
                                   .promiscuous = true };
    cfg.groups = groups;
    cfg.ngroups = n;
    memset(ts, 0, sizeof(ts));
    memset(played, 0, sizeof(played));
    follow = 0;
    clockMs += 20000;
    tetra_tmo_init(&rx, &cfg);
    tetraStatus_setFilter(all, 0, groups, n);
    tetraStatus_reset();
    run(18 * 4 * 5);
}

int main(void)
{
    static const uint32_t group[] = { 2003 };

    start(true, NULL, 0);
    setup(2, 5, 102, 2002, 7002);
    run(8);
    setup(3, 6, 103, 2003, 7003);
    run(72);
    expect("two calls, the first one heard",
           "1 TS2 7002>2002 | TS3 7003>2003");

    ts[4] = (struct tx){ .marker = 7 };
    run(72);
    expect("a call joined late on TS4",
           "1 TS2 7002>2002 | TS3 7003>2003 | TS4 0>0");

    ts[4].pdu = 1;
    ts[4].gssi = 2004;
    ts[4].talker = 7004;
    ts[4].id = 104;
    run(72);
    expect("its next talker, on TS4 itself",
           "1 TS2 7002>2002 | TS3 7003>2003 | TS4 7004>2004");
    if (played[3] + played[4] != 0)
        errors++;

    ts[2].marker = 0;
    run(150);
    expect("TS2 stops: the speaker and the card go to the next one",
           "1 TS3 7003>2003 | TS4 7004>2004");

    start(false, group, 1);
    setup(2, 5, 102, 2002, 7002);
    run(72);
    expect("filter on 2003: 2002 alone is not a call heard",
           "0 TS0 0>0 | TS2 7002>2002");
    setup(3, 6, 103, 2003, 7003);
    run(72);
    expect("filter on 2003: 2002 beside it",
           "1 TS3 7003>2003 | TS2 7002>2002");
    if (played[2] != 0)
        errors++;
    printf("played TS2 %u TS3 %u TS4 %u\n", played[2], played[3], played[4]);

    start(true, NULL, 0);
    setup(2, 5, 102, 2002, 7002);
    run(8);
    ts[3] = (struct tx){ .marker = 9 };
    run(20);
    ts[3].pdu = 1;
    ts[3].enc = 2;
    ts[3].gssi = 0xabcdef;
    run(40);
    expect("encrypted signalling on TS3: its address is not shown",
           "1 TS2 7002>2002 | TS3 0>0 enc");

    printf("%d error(s)\n", errors);
    return errors != 0;
}
