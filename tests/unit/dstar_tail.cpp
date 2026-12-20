/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * D-STAR, what goes on the air after PTT release. dv_io keeps feeding the
 * microphone into dv_link while the call closes (the superframe is
 * finished before the end pattern, up to 400 ms). The voice after the
 * release must be the speech captured before it, then the standard
 * D-STAR silence frame: never the microphone after the release (the PTT
 * click, handling noise), which the far end hears as artefacts at the
 * end of every over. The other modes stop encoding once closing.
 *
 * The vocoder is replaced by a codec that writes the number of the
 * microphone frame into the voice frame, so each frame on the air tells
 * which microphone frame it came from.
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <vector>
#include <stdint.h>

extern "C" {
#include "core/dsp.h"
#include "core/dv_config.h"
#include "protocols/dv/gmsk.h"
#include "protocols/mbe_codec.h"
#include "rtx/dv_link.h"
}

extern "C" long long getTick()
{
    return 0;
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

/*
 * The microphone frame number is in the signs of its first 16 samples
 * (dv_link applies its microphone gain first, which keeps the signs).
 * Frame = a5 5a, then that number, big endian.
 */
extern "C" int mbe_encode(int kind, const int16_t *pcm, uint8_t *bits)
{
    unsigned no = 0;

    if (kind != MBE_DSTAR)
        return -1;
    for (int i = 0; i < 16; i++)
        no |= (pcm[i] > 0 ? 1u : 0u) << i;
    memset(bits, 0, 9);
    bits[0] = 0xa5;
    bits[1] = 0x5a;
    bits[2] = (uint8_t) (no >> 8);
    bits[3] = (uint8_t) no;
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
    return -1;
}

extern "C" int mbe_encode_imbe_vw(const int16_t *pcm, uint8_t *air)
{
    (void) pcm;
    (void) air;
    return -1;
}

extern "C" int mbe_encode_imbe_p25(const int16_t *pcm, uint8_t *bits)
{
    (void) pcm;
    (void) bits;
    return -1;
}

/* --- The call ------------------------------------------------------ */

static const uint8_t ds_null[9] = { 0x9e, 0x8d, 0x32, 0x88, 0x26,
                                    0x1a, 0x3f, 0x61, 0xe8 };
static const uint8_t ds_dsync[24] = {
    1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 0, 1, 0, 0, 0
};
static const uint8_t ds_eot[6] = { 0x55, 0x55, 0x55, 0x55, 0xc8, 0x7a };

enum { HALF = 960, AFTER_RELEASE = 1000 };

/* One 20 ms half as dv_io's pump_tx does it: the samples (from what
 * dv_link_tx left over, then new chunks), the microphone frame of that
 * half, and the encoder thread's turn. */
static int16_t chunk[8192];
static size_t chunk_len;
static size_t chunk_pos;

static size_t half(rtxStatus_t *st, int16_t *out, int16_t mic_no)
{
    size_t n = 0;
    int16_t mic[MBE_PCM];

    while (n < HALF) {
        if (chunk_pos >= chunk_len) {
            chunk_len = dv_link_tx(NULL, chunk, 8192, st);
            chunk_pos = 0;
            if (chunk_len == 0)
                break;
        }
        size_t k = chunk_len - chunk_pos;

        if (k > HALF - n)
            k = HALF - n;
        memcpy(out + n, chunk + chunk_pos, k * sizeof(int16_t));
        chunk_pos += k;
        n += k;
    }
    for (int i = 0; i < MBE_PCM; i++)
        mic[i] = (int16_t) ((i < 16 && ((mic_no >> i) & 1)) ? 300 : -300);
    dv_link_push_mic(mic);
    while (dv_link_prime(st))
        ;
    return n;
}

TEST_CASE("D-STAR sends no microphone after PTT release", "[dstar][tx]")
{
    static int16_t wave[1 << 20];
    static uint8_t bits[1 << 17];

    /* PTT released at different places in a superframe */
    for (int speech = 60; speech < 102; speech += 5) {
        rtxStatus_t st;
        size_t n = 0;
        int16_t mic_no = 1;
        int h;

        memset(&st, 0, sizeof(st));
        dv_config_defaults(&st.dv, "F4ABC");
        dv_link_reset(DV_KIND_DSTAR, 4800);
        chunk_len = 0;
        chunk_pos = 0;
        for (h = 0; h < speech; h++)
            n += half(&st, wave + n, mic_no++);
        dv_link_end();
        mic_no = AFTER_RELEASE;
        for (h = 0; h < 60 && !(dv_link_finished() && chunk_pos >= chunk_len);
             h++)
            n += half(&st, wave + n, mic_no++);
        REQUIRE(dv_link_finished());
        memset(wave + n, 0, 2 * HALF * sizeof(int16_t));
        n += 2 * HALF;

        size_t nb = gmsk_demod(wave, n, bits, sizeof(bits));
        long first = -1;
        long eot = -1;

        for (size_t i = 0; i + 24 <= nb && first < 0; i++)
            if (memcmp(bits + i, ds_dsync, 24) == 0)
                first = (long) i - 72;
        for (size_t i = 0; i + 48 <= nb && eot < 0; i++) {
            unsigned e = 0;

            for (unsigned k = 0; k < 48; k++)
                e += bits[i + k] != ((ds_eot[k >> 3] >> (k & 7)) & 1u);
            if (e <= 1)
                eot = (long) i;
        }
        REQUIRE(first >= 0);
        REQUIRE(eot > first);
        REQUIRE((eot - first) % 96 == 0);

        int last_mic = 0;
        unsigned voice = 0;
        unsigned silence = 0;
        unsigned late = 0;
        bool silence_seen = false;
        bool voice_after_silence = false;

        for (long f = first; f < eot; f += 96) {
            uint8_t msb[9] = { 0 };
            uint8_t lsb[9] = { 0 };

            for (int i = 0; i < 72; i++) {
                msb[i >> 3] |= (uint8_t) (bits[f + i] << (7 - (i & 7)));
                lsb[i >> 3] |= (uint8_t) (bits[f + i] << (i & 7));
            }
            if (memcmp(lsb, ds_null, 9) == 0) {
                silence++;
                silence_seen = true;
                continue;
            }
            REQUIRE(msb[0] == 0xa5);
            REQUIRE(msb[1] == 0x5a);
            int no = (msb[2] << 8) | msb[3];

            if (no >= AFTER_RELEASE)
                late++;
            if (silence_seen)
                voice_after_silence = true;
            last_mic = no;
            voice++;
        }
        INFO("speech halves " << speech << ", voice frames " << voice
                              << ", last mic frame " << last_mic
                              << ", silence " << silence);
        /* Nothing captured after the release goes on the air */
        REQUIRE(late == 0);
        /* The speech before the release is not cut short */
        REQUIRE(last_mic >= speech - 4);
        /* Silence only once the speech is out, up to the superframe end */
        REQUIRE_FALSE(voice_after_silence);
        REQUIRE(silence < 21);
    }
}

/*
 * digiham (OpenWebRX's D-STAR decoder, dstar_phase.cpp) looks for the
 * end pattern only where a frame's 24 slow data bits are: 48 bits from
 * there (the whole end pattern), or 24 bits ("1010..." then the end
 * sync, its second half). Until then it plays every 72 bits as voice,
 * and it drops the call only after missing data syncs for up to four
 * superframes: an end it does not see is heard as noise played as
 * voice for over a second. MMDVM's modem sends the end pattern three
 * times back to back, which puts its second half on that place.
 */
static unsigned digiham_voice_frames(const uint8_t *bits, size_t nb,
                                     long first, bool *ended)
{
    static const uint8_t term[48] = {
        1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0,
        1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0,
        0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1, 1, 1, 1, 0
    };
    int sync_count = 1;
    int frame_count = 20;       /* the first frame carries a data sync */
    unsigned out = 0;
    size_t at = (size_t) first;

    *ended = false;
    while (at + 72 + 48 <= nb) {
        if (sync_count >= 1)
            out++;
        at += 72;
        const uint8_t *d = bits + at;
        unsigned e48 = 0;
        unsigned e24 = 0;

        for (int i = 0; i < 48; i++)
            e48 += d[i] != term[i];
        for (int i = 0; i < 24; i++)
            e24 += d[i] != term[24 + i];
        at += 24;
        if (e48 <= 1 || e24 <= 1) {
            *ended = true;
            return out;
        }
        if (frame_count >= 20) {
            unsigned e = 0;

            for (int i = 0; i < 24; i++)
                e += d[i] != ds_dsync[i];
            if (e > 1) {
                if (--sync_count < 0)
                    return out;
            } else if (++sync_count > 3) {
                sync_count = 3;
            }
            frame_count = 0;
        } else {
            frame_count++;
        }
    }
    return out;
}

TEST_CASE("D-STAR end is seen by OpenWebRX's decoder", "[dstar][tx]")
{
    static int16_t wave[1 << 20];
    static uint8_t bits[1 << 17];
    uint32_t noise = 12345;

    for (int speech = 60; speech < 102; speech += 7) {
        rtxStatus_t st;
        size_t n = 0;
        int h;

        memset(&st, 0, sizeof(st));
        dv_config_defaults(&st.dv, "F4ABC");
        dv_link_reset(DV_KIND_DSTAR, 4800);
        chunk_len = 0;
        chunk_pos = 0;
        for (h = 0; h < speech; h++)
            n += half(&st, wave + n, (int16_t) (h + 1));
        dv_link_end();
        for (h = 0; h < 60 && !(dv_link_finished() && chunk_pos >= chunk_len);
             h++)
            n += half(&st, wave + n, AFTER_RELEASE);
        REQUIRE(dv_link_finished());
        n += dv_link_tx_flush(wave + n, 4096);
        /* dv_io: two silent halves, then the carrier drops */
        memset(wave + n, 0, 2 * HALF * sizeof(int16_t));
        n += 2 * HALF;

        size_t nb = gmsk_demod(wave, n, bits, sizeof(bits));
        long first = -1;

        for (size_t i = 0; i + 24 <= nb && first < 0; i++)
            if (memcmp(bits + i, ds_dsync, 24) == 0)
                first = (long) i - 72;
        REQUIRE(first >= 0);
        /* Frames on the air: up to the end pattern (one at most 1 bit off) */
        long eot = -1;

        for (size_t i = (size_t) first; i + 48 <= nb && eot < 0; i++) {
            unsigned e = 0;

            for (unsigned k = 0; k < 48; k++)
                e += bits[i + k] != ((ds_eot[k >> 3] >> (k & 7)) & 1u);
            if (e <= 1)
                eot = (long) i;
        }
        REQUIRE(eot > first);
        unsigned sent = (unsigned) ((eot - first) / 96);

        /* After the carrier: noise for two seconds */
        for (unsigned i = 0; i < 9600 && nb < sizeof(bits); i++) {
            noise = noise * 1103515245u + 12345u;
            bits[nb++] = (uint8_t) ((noise >> 16) & 1u);
        }
        bool ended;
        unsigned played = digiham_voice_frames(bits, nb, first, &ended);

        INFO("speech halves " << speech << ", frames sent " << sent
                              << ", frames played " << played);
        REQUIRE(ended);
        /* At most the end pattern's own slot played: 20 ms, not noise */
        REQUIRE(played <= sent + 1);
    }
}
