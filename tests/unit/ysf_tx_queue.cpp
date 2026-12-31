/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * C4FM transmit with an encoder that takes its time, as on the C62: 15 to
 * 18 ms for each 20 ms block, held back now and then by a screen redraw.
 * No frame may go out with silence in it, no microphone block may be
 * lost, and the voice recorded before PTT release must all be sent.
 *
 * With one frame of five blocks, encoded only once the previous one had
 * left, 1 frame in 5 went out as coded silence (IQ captures, 22/12/2026).
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <vector>
#include <stdint.h>

extern "C" {
#include "core/dsp.h"
#include "core/dv_config.h"
#include "protocols/YSF/ysf.h"
#include "protocols/mbe_codec.h"
#include "rtx/dv_link.h"
}

static long long now;

extern "C" long long getTick()
{
    return now;
}

extern "C" int16_t dsp_dcBlockFilter(struct dcBlock *dcb, int16_t sample)
{
    (void) dcb;
    return sample;
}

/* --- Marking codec ------------------------------------------------- */

extern "C" bool mbe_available(void)
{
    return true;
}

extern "C" bool mbe_can_encode(int kind)
{
    (void) kind;
    return true;
}

/* The microphone frames coded, by the number in their first sample */
static std::vector<int> coded;

extern "C" int mbe_encode(int kind, const int16_t *pcm, uint8_t *bits)
{
    memset(bits, 0, 9);
    /* DMR: call() counts in steps of 16, over the gain before it */
    if (kind == MBE_PLUS && pcm[0] > 0)
        coded.push_back(pcm[0]);
    return 0;
}

extern "C" int mbe_decode(int kind, const uint8_t *bits, int16_t *pcm)
{
    (void) kind;
    (void) bits;
    (void) pcm;
    return -1;
}

extern "C" int mbe_decode_ambe49(const uint8_t *parms, int16_t *pcm)
{
    (void) parms;
    (void) pcm;
    return -1;
}

extern "C" int mbe_encode_ambe49(const int16_t *pcm, uint8_t *parms)
{
    (void) pcm;
    (void) parms;
    return -1;
}

extern "C" int mbe_decode_imbe_vw(const uint8_t *air, int16_t *pcm)
{
    (void) air;
    (void) pcm;
    return -1;
}

extern "C" int mbe_prepare_imbe_vw(void)
{
    return 0;
}

/* VW hands the microphone over as it is: no gain before the vocoder */
extern "C" int mbe_encode_imbe_vw(const int16_t *pcm, uint8_t *air)
{
    memset(air, 0, 18);
    if (pcm[0] > 0)
        coded.push_back(pcm[0]);
    return 0;
}

extern "C" int mbe_encode_imbe_p25(const int16_t *pcm, uint8_t *bits)
{
    memset(bits, 0, 144);
    if (pcm[0] > 0)
        coded.push_back(pcm[0]);
    return 0;
}

/* --- The call ------------------------------------------------------ */

struct Result {
    unsigned frames;    /* communication frames while the PTT is held */
    unsigned silent;    /* of those, with silence in them */
    int pushed;         /* microphone blocks before PTT release */
    bool finished;
};

/*
 * dv_io in 1 ms steps: every 20 ms a half of 160 samples is filled, then
 * the microphone block of the last 20 ms comes in. The encoder thread
 * takes enc_ms a block and loses stall_ms every stall_every ms.
 */
static Result call(int kind, int seconds, int enc_ms, int stall_every, int stall_ms)
{
    static int16_t wave[4096];
    rtxStatus_t st;
    Result r = { 0, 0, 0, false };
    size_t have = 0;
    int work = 0;
    const int release = seconds * 1000;
    unsigned a, b;

    memset(&st, 0, sizeof(st));
    dv_config_defaults(&st.dv, "F4ABC");
    st.dv.ysf_dt = YSF_DT_VOICE_FR;
    coded.clear();
    dv_link_reset(kind, 4800);
    dv_link_stats(&a, &b, &r.frames, &r.silent);
    coded.clear();
    for (now = 0; now < release + 2000 &&
                  !(now > release && dv_link_finished()); now++) {
        if (now == release) {
            dv_link_stats(&a, &b, &r.frames, &r.silent);
            dv_link_end();
        }
        if (now % 20 == 0) {
            int16_t mic[160] = { 0 };

            while (have < 160) {
                size_t n = dv_link_tx(NULL, wave, 4096, &st);

                if (n == 0)
                    break;
                have += n;
            }
            have = have > 160 ? have - 160 : 0;
            mic[0] = (int16_t) ((now / 20 + 1) * (kind == DV_KIND_DMR ? 16 : 1));
            dv_link_push_mic(mic);
            if (now < release)
                r.pushed++;
        }
        if (stall_every > 0 && now % stall_every < stall_ms)
            continue;
        if (++work >= enc_ms && dv_link_prime(&st))
            work = 0;
    }
    r.finished = dv_link_finished();
    return r;
}

TEST_CASE("C4FM voice goes out whole with a slow encoder", "[ysf][tx]")
{
    static const struct {
        int enc_ms;
        int stall_every;
        int stall_ms;
    } cases[] = { { 5, 0, 0 },     { 15, 0, 0 },    { 18, 0, 0 },
                  { 15, 500, 40 }, { 14, 300, 50 }, { 17, 1000, 60 } };

    for (const auto &tc : cases) {
        Result r = call(DV_KIND_YSF, 20, tc.enc_ms, tc.stall_every, tc.stall_ms);

        INFO("encode " << tc.enc_ms << " ms, " << tc.stall_ms << " ms lost every "
                       << tc.stall_every << " ms: " << r.silent
                       << " frames with silence of " << r.frames << ", coded "
                       << coded.size() << " of " << r.pushed);
        CHECK(r.frames > 190);
        CHECK(r.silent == 0);
        CHECK(r.finished);
        CHECK(coded.size() == (size_t) r.pushed);
        for (size_t i = 0; i < coded.size(); i++)
            REQUIRE(coded[i] == (int) i + 1);
    }
}

TEST_CASE("C4FM voice comes back after a long hold of the encoder", "[ysf][tx]")
{
    /* 150 ms lost once: silence for that long at most, then none */
    Result r = call(DV_KIND_YSF, 20, 15, 10000, 150);

    INFO("silent " << r.silent << " of " << r.frames);
    CHECK(r.silent <= 2);
    CHECK(r.finished);
}

TEST_CASE("P25 voice goes out whole, to the end", "[p25][tx]")
{
    /* PTT released anywhere in an LDU pair (360 ms) */
    for (int extra = 0; extra < 18; extra++) {
        static int16_t wave[4096];
        rtxStatus_t st;
        unsigned a, b, frames, silent;
        const int blocks = 200 + extra;
        size_t have = 0;
        int t = 0;

        memset(&st, 0, sizeof(st));
        dv_config_defaults(&st.dv, "F4ABC");
        dv_link_reset(DV_KIND_P25, 4800);
        dv_link_stats(&a, &b, &frames, &silent);
        coded.clear();
        for (; t < blocks + 200 && !(t > blocks && dv_link_finished()); t++) {
            int16_t mic[160] = { 0 };

            if (t == blocks)
                dv_link_end();
            while (have < 160) {
                size_t n = dv_link_tx(NULL, wave, 4096, &st);

                if (n == 0)
                    break;
                have += n;
            }
            have = have > 160 ? have - 160 : 0;
            if (t < blocks) {
                mic[0] = (int16_t) (t + 1);
                dv_link_push_mic(mic);
                dv_link_prime(&st);
            }
        }
        dv_link_stats(&a, &b, &frames, &silent);
        INFO("blocks " << blocks << ", LDUs " << frames << ", of silence "
                       << silent);
        CHECK(dv_link_finished());
        CHECK(coded.size() == (size_t) blocks);
        /* Every block coded is in an LDU; the first LDU has none yet */
        CHECK((frames - silent) * 9 >= (unsigned) blocks);
        CHECK(silent <= 3);
    }
}

TEST_CASE("DMR voice goes out whole with a slow encoder", "[dmr][tx]")
{
    static const struct {
        int enc_ms;
        int stall_every;
        int stall_ms;
    } cases[] = { { 5, 0, 0 },     { 15, 0, 0 },    { 18, 0, 0 },
                  { 15, 500, 40 }, { 14, 300, 50 }, { 17, 1000, 60 } };

    for (const auto &tc : cases) {
        Result r = call(DV_KIND_DMR, 20, tc.enc_ms, tc.stall_every,
                        tc.stall_ms);

        INFO("encode " << tc.enc_ms << " ms, " << tc.stall_ms << " ms lost every "
                       << tc.stall_every << " ms: " << r.silent
                       << " bursts with silence of " << r.frames << ", coded "
                       << coded.size() << " of " << r.pushed);
        CHECK(r.frames > 320);
        CHECK(r.silent == 0);
        CHECK(r.finished);
        CHECK(coded.size() == (size_t) r.pushed);
        for (size_t i = 1; i < coded.size(); i++)
            REQUIRE(coded[i] > coded[i - 1]);
    }
}
