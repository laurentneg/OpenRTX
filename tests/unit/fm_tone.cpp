/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <string>

extern "C" {
#include "core/fm_tone.h"
}

static std::string text(const fmInfo_t &fm, bool tx)
{
    char buf[8];

    fm_tone_text(buf, sizeof(buf), &fm, tx);
    return buf;
}

/* Same bits from another starting point: what a receiver cannot tell */
static bool same_loop(uint32_t a, uint32_t b)
{
    for (int i = 0; i < 23; i++) {
        if ((((a >> i) | (a << (23 - i))) & 0x7FFFFF) == b)
            return true;
    }
    return false;
}

TEST_CASE("The stored channel keeps its size", "[fmtone]")
{
    REQUIRE(sizeof(fmInfo_t) == sizeof(m17Info_t));
    REQUIRE(offsetof(channel_t, fm) == 89);
    REQUIRE(offsetof(channel_t, tetra) == 94);
}

TEST_CASE("DCS code words", "[fmtone]")
{
    REQUIRE(dcs_codeword(0023, false) == 0x763813);
    REQUIRE(dcs_codeword(0023, true) == (0x763813 ^ 0x7FFFFF));
    /* Known pair: 023 inverted is 047 */
    REQUIRE(same_loop(dcs_codeword(0023, true), dcs_codeword(0047, false)));

    /* No two codes of the list look alike; each inverse is in the list */
    for (int a = 0; a < DCS_CODE_NUM; a++) {
        int inverse = 0;

        if (a > 0)
            REQUIRE(dcs_code[a] > dcs_code[a - 1]);
        for (int b = 0; b < DCS_CODE_NUM; b++) {
            uint32_t w = dcs_codeword(dcs_code[b], false);

            if (a != b)
                REQUIRE_FALSE(same_loop(dcs_codeword(dcs_code[a], false), w));
            inverse += same_loop(dcs_codeword(dcs_code[a], true), w);
        }
        REQUIRE(inverse == 1);
    }
}

TEST_CASE("Channels of older firmware have no DCS", "[fmtone]")
{
    /* Bytes found in channels of the radio: 5 bytes from offset 89 */
    const uint8_t seen[][5] = { { 0, 0, 0, 0, 0 },
                                { 0, 0, 0, 0x0f, 0 },
                                { 0x24, 0x24, 0, 0x0f, 0 },
                                { 0x00, 0x25, 0, 0, 0 },
                                { 0x24, 0x62, 0, 0x0f, 0 } };

    for (const auto &raw : seen) {
        fmInfo_t fm;

        memcpy(&fm, raw, sizeof(fm));
        REQUIRE(fm_tone_type(&fm, false) == FM_TONE_OFF);
        REQUIRE(fm_tone_type(&fm, true) ==
                ((raw[1] & 1) ? FM_TONE_CTCSS : FM_TONE_OFF));

        /* The first DCS code set does not wake up what was there */
        fm_tone_set(&fm, true, FM_TONE_DCS_N, 0);
        REQUIRE(text(fm, true) == "023N");
        REQUIRE(fm_tone_type(&fm, false) == FM_TONE_OFF);
    }
}

TEST_CASE("Kind first, then value, RX and TX apart", "[fmtone]")
{
    fmInfo_t fm;

    fm_tone_clear(&fm);
    fm_tone_stepValue(&fm, false, 1);
    REQUIRE(fm_tone_type(&fm, false) == FM_TONE_OFF);

    fm_tone_stepType(&fm, false, 1, true);
    REQUIRE(text(fm, false) == "67.0");
    fm_tone_stepValue(&fm, false, 1);
    REQUIRE(text(fm, false) == "69.3");
    fm_tone_stepType(&fm, false, 1, true);
    REQUIRE(text(fm, false) == "023N");
    fm_tone_stepValue(&fm, false, -1);
    REQUIRE(text(fm, false) == "754N");
    fm_tone_stepType(&fm, false, 1, true);
    REQUIRE(text(fm, false) == "754I");
    REQUIRE(fm_tone_value(&fm, false) == (0754 | FM_DCS_INVERTED));
    REQUIRE(text(fm, true) == "-");

    fm_tone_set(&fm, true, FM_TONE_CTCSS, 8);
    REQUIRE(fm_tone_value(&fm, true) == 885);
    REQUIRE(text(fm, false) == "754I");

    /* Off and back: each kind has kept its value */
    fm_tone_stepType(&fm, false, 1, true);
    REQUIRE(fm_tone_type(&fm, false) == FM_TONE_OFF);
    fm_tone_stepType(&fm, false, 1, true);
    REQUIRE(text(fm, false) == "69.3");
    fm_tone_stepType(&fm, false, 1, true);
    REQUIRE(text(fm, false) == "754N");

    /* A radio without DCS never reaches it */
    fm_tone_clear(&fm);
    fm_tone_stepType(&fm, true, -1, false);
    REQUIRE(fm_tone_type(&fm, true) == FM_TONE_CTCSS);
}

TEST_CASE("An older firmware turns the CTCSS on: it wins", "[fmtone]")
{
    fmInfo_t fm;

    fm_tone_clear(&fm);
    fm_tone_set(&fm, true, FM_TONE_DCS_N, 3);
    REQUIRE(fm.txToneEn == 0);          // No tone for it, not a wrong one
    fm.txToneEn = 1;
    fm.txTone = 8;
    REQUIRE(text(fm, true) == "88.5");
}

TEST_CASE("Quick keys", "[fmtone]")
{
    fmInfo_t fm;
    const char *want[][2] = { { "88.5", "-" }, { "-", "88.5" },
                              { "88.5", "88.5" }, { "023N", "-" },
                              { "-", "023N" }, { "023N", "023N" },
                              { "-", "-" } };

    fm_tone_clear(&fm);
    fm.rxTone = 8;
    fm.txTone = 8;
    for (const auto &w : want) {
        fm_tone_quickMode(&fm, true);
        REQUIRE(text(fm, false) == w[0]);
        REQUIRE(text(fm, true) == w[1]);
    }

    /* Without DCS: the four steps of before */
    for (int i = 0; i < 4; i++)
        fm_tone_quickMode(&fm, false);
    REQUIRE(fm_tone_type(&fm, false) == FM_TONE_OFF);
    REQUIRE(fm_tone_type(&fm, true) == FM_TONE_OFF);

    /* Off: the CTCSS tone still moves, for both */
    fm_tone_quickValue(&fm, 1);
    REQUIRE(fm.rxTone == 9);
    REQUIRE(fm.txTone == 9);

    /* On one side: its own value; each side keeps its polarity */
    fm_tone_set(&fm, false, FM_TONE_DCS_I, 5);
    fm_tone_quickValue(&fm, 1);
    REQUIRE(text(fm, false) == "043I");
    fm_tone_set(&fm, true, FM_TONE_DCS_N, 0);
    fm_tone_quickValue(&fm, 1);
    REQUIRE(text(fm, true) == "025N");
    REQUIRE(text(fm, false) == "025I");

    /* Different kinds: back to Off */
    fm_tone_set(&fm, false, FM_TONE_CTCSS, 8);
    fm_tone_quickMode(&fm, true);
    REQUIRE(fm_tone_type(&fm, false) == FM_TONE_OFF);
    REQUIRE(fm_tone_type(&fm, true) == FM_TONE_OFF);
}

TEST_CASE("Reverse exchanges the tones, compare sees them", "[fmtone]")
{
    fmInfo_t fm, was;

    fm_tone_clear(&fm);
    fm_tone_set(&fm, false, FM_TONE_CTCSS, 8);
    fm_tone_set(&fm, true, FM_TONE_DCS_I, 1);
    was = fm;
    fm_tone_swap(&fm);
    REQUIRE(text(fm, false) == "025I");
    REQUIRE(text(fm, true) == "88.5");
    REQUIRE_FALSE(fm_tone_same(&fm, &was));
    fm_tone_swap(&fm);
    REQUIRE(fm_tone_same(&fm, &was));

    /* A value kept while Off is not a difference */
    fm_tone_set(&fm, true, FM_TONE_OFF, 0);
    was = fm;
    was.txDcs = 9;
    REQUIRE(fm_tone_same(&fm, &was));
}
