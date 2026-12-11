/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include "protocols/NXDN/nxdn.h"
#include "protocols/NXDN/nxdn_l3.h"

/* A voice frame whose SACCH carries one quarter of msg (structure 3..0). */
static void voice_frame(const uint8_t msg[9], unsigned part, uint8_t out[48])
{
    nxdn_frame_t f;

    std::memset(&f, 0, sizeof(f));
    f.rfct = 2;
    f.fct = 2;
    f.option = 3;
    f.ran = 1;
    f.structure = (uint8_t)(3u - part);
    for (unsigned i = 0; i < 18; i++)
    {
        unsigned at = part * 18u + i;

        if (msg[at >> 3] & (0x80u >> (at & 7)))
            f.payload[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
    }
    REQUIRE(nxdn_frame_encode(&f, out) == 0);
}

/* What dv_link does with one received frame. */
static int receive(nxdn_l3_rx_t *rx, const uint8_t bits[48])
{
    nxdn_frame_t f;
    uint8_t l3[10];
    int r = 0;

    if (nxdn_frame_decode(bits, &f) != 0)
        return -1;
    if (f.fct == 2 || f.fct == 3)
        r |= nxdn_l3_sacch(rx, f.structure, f.payload);
    if (f.option != 3 && nxdn_facch1_decode(bits, l3) == 0)
        r |= nxdn_l3_message(rx, l3, sizeof(l3));
    return r;
}

static void vcall(uint16_t src, uint16_t dst, uint8_t msg[9])
{
    std::memset(msg, 0, 9);
    msg[0] = NXDN_MSG_VCALL;
    msg[2] = 1u << 5;
    msg[3] = (uint8_t)(src >> 8);
    msg[4] = (uint8_t)src;
    msg[5] = (uint8_t)(dst >> 8);
    msg[6] = (uint8_t)dst;
}

static void superframe(nxdn_l3_rx_t *rx, const uint8_t msg[9])
{
    uint8_t bits[48];

    for (unsigned p = 0; p < 4; p++)
    {
        voice_frame(msg, p, bits);
        REQUIRE(receive(rx, bits) >= 0);
    }
}

TEST_CASE("NXDN FACCH1 header round trip", "[nxdn][l3]")
{
    uint8_t bits[48];
    uint8_t l3[10];

    REQUIRE(nxdn_header_encode(1, 12152, 4000, 0, bits) == 0);
    REQUIRE(nxdn_facch1_decode(bits, l3) == 0);
    REQUIRE((l3[0] & 0x3f) == NXDN_MSG_VCALL);
    REQUIRE(((l3[3] << 8) | l3[4]) == 12152);
    REQUIRE(((l3[5] << 8) | l3[6]) == 4000);

    /* A few flipped bits are corrected; voice-only frames have none. */
    bits[20] ^= 0x10;
    bits[30] ^= 0x01;
    REQUIRE(nxdn_facch1_decode(bits, l3) == 0);
    REQUIRE(((l3[3] << 8) | l3[4]) == 12152);
    {
        uint8_t msg[9];

        vcall(1, 2, msg);
        voice_frame(msg, 0, bits);
        REQUIRE(nxdn_facch1_decode(bits, l3) != 0);
    }
}

TEST_CASE("NXDN call: header, SACCH, alias, release", "[nxdn][l3]")
{
    nxdn_l3_rx_t rx;
    uint8_t bits[48];
    uint8_t msg[9];
    uint8_t al[4][9];
    unsigned n;

    nxdn_l3_reset(&rx);
    REQUIRE(nxdn_header_encode(1, 12152, 4000, 0, bits) == 0);
    REQUIRE((receive(&rx, bits) & NXDN_L3_IDS) != 0);
    REQUIRE(rx.src == 12152);
    REQUIRE(rx.dst == 4000);

    vcall(12152, 4000, msg);
    superframe(&rx, msg);
    REQUIRE(rx.src == 12152);

    n = nxdn_alias_encode("F4ALT Laurent", al);
    REQUIRE(n == 4);
    for (unsigned s = 0; s < n; s++)
    {
        REQUIRE(rx.alias[0] == '\0');
        superframe(&rx, al[s]);
    }
    REQUIRE(std::strcmp(rx.alias, "F4ALT Laurent") == 0);

    REQUIRE(nxdn_header_encode(1, 12152, 4000, 1, bits) == 0);
    REQUIRE((receive(&rx, bits) & NXDN_L3_END) != 0);
    REQUIRE(rx.src == 12152);
}

TEST_CASE("NXDN late entry: IDs and alias from the SACCH only", "[nxdn][l3]")
{
    nxdn_l3_rx_t rx;
    uint8_t bits[48];
    uint8_t msg[9];
    uint8_t al[4][9];
    unsigned n;

    nxdn_l3_reset(&rx);
    vcall(12152, 4000, msg);

    /* Joined in the middle of a superframe: those parts are dropped. */
    voice_frame(msg, 2, bits);
    receive(&rx, bits);
    voice_frame(msg, 3, bits);
    receive(&rx, bits);
    REQUIRE(rx.ids == 0);

    superframe(&rx, msg);
    REQUIRE(rx.ids == 1);
    REQUIRE(rx.src == 12152);
    REQUIRE(rx.dst == 4000);

    /* Alias segments arrive in any order, out of a short alias. */
    n = nxdn_alias_encode("ON4XY", al);
    REQUIRE(n == 2);
    superframe(&rx, al[1]);
    superframe(&rx, msg);
    superframe(&rx, al[0]);
    REQUIRE(std::strcmp(rx.alias, "ON4XY") == 0);
}

TEST_CASE("NXDN parts of two messages are not mixed", "[nxdn][l3]")
{
    nxdn_l3_rx_t rx;
    uint8_t bits[48];
    uint8_t a[9];
    uint8_t b[9];

    nxdn_l3_reset(&rx);
    vcall(111, 222, a);
    vcall(333, 444, b);
    voice_frame(a, 0, bits);
    receive(&rx, bits);
    voice_frame(a, 1, bits);
    receive(&rx, bits);
    /* Part 2 lost: the next part 3 must not finish a's message. */
    voice_frame(b, 3, bits);
    receive(&rx, bits);
    REQUIRE(rx.ids == 0);
    /* Nor may later parts until a new part 0. */
    voice_frame(b, 2, bits);
    receive(&rx, bits);
    voice_frame(b, 3, bits);
    receive(&rx, bits);
    REQUIRE(rx.ids == 0);
    superframe(&rx, b);
    REQUIRE(rx.src == 333);
}

TEST_CASE("NXDN two calls in a row keep no stale ID or alias", "[nxdn][l3]")
{
    nxdn_l3_rx_t rx;
    uint8_t bits[48];
    uint8_t msg[9];
    uint8_t al[4][9];
    unsigned n;

    nxdn_l3_reset(&rx);
    REQUIRE(nxdn_header_encode(1, 12152, 4000, 0, bits) == 0);
    receive(&rx, bits);
    n = nxdn_alias_encode("FIRST", al);
    for (unsigned s = 0; s < n; s++)
        superframe(&rx, al[s]);
    REQUIRE(std::strcmp(rx.alias, "FIRST") == 0);
    REQUIRE(nxdn_header_encode(1, 12152, 4000, 1, bits) == 0);
    receive(&rx, bits);

    /* Second call, another station, joined late: no header. */
    vcall(2345, 10, msg);
    superframe(&rx, msg);
    REQUIRE(rx.src == 2345);
    REQUIRE(rx.dst == 10);
    REQUIRE(rx.alias[0] == '\0');

    /* Same station again after its release: alias heard anew. */
    REQUIRE(nxdn_header_encode(1, 2345, 10, 1, bits) == 0);
    receive(&rx, bits);
    REQUIRE(nxdn_header_encode(1, 2345, 10, 0, bits) == 0);
    receive(&rx, bits);
    REQUIRE(rx.alias[0] == '\0');
    REQUIRE(rx.src == 2345);
}
