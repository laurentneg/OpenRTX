/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * C4FM transmit voice, end to end with the real vocoder
 * (scripts/c62/ysf_audio_test.sh builds it with mbevocoder).
 *
 * Speech goes through dv_link as the radio feeds it (five microphone
 * frames, the encoder, one C4FM frame every 100 ms), the samples through
 * a root-raised cosine receiver, and the voice channel out of each frame
 * the way OpenWebRX's digiham reads it (src/ysf_decoder/ysf_phase.cpp):
 *
 * - V/D1: five 36-dibit blocks at 36 + 72 i, AMBE+2 with FEC (DMR);
 * - DN:   five 52-dibit blocks at 20 + 72 i, 26x4 de-interleave,
 *         de-whitening, tribit majority on the first 27 bits;
 * - VW:   five 72-dibit IMBE blocks at 72 i.
 *
 * Each block must hold the bits the same encoder gives for the same
 * speech without the link (a first run brings the encoders' state to
 * where the second starts). With the old DN whitening table, bit 46 of
 * the 49 was wrong in every DN block. The V/D1 blocks are also read
 * as digiham 0.6 does ('=' for '|=' in decodeV1VoicePayload): none
 * comes out right, whatever the transmitter, so OpenWebRX plays no V/D1.
 *
 * Usage: ysf_audio <speech.raw s16 8 kHz> [<wav output directory>]
 */

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>
#include <stdint.h>

extern "C" {
#include "core/dsp.h"
#include "core/dv_config.h"
#include "protocols/YSF/ysf.h"
#include "protocols/mbe_codec.h"
#include "rtx/dv_link.h"
}

extern "C" long long getTick()
{
    using namespace std::chrono;

    return duration_cast<milliseconds>(
               steady_clock::now().time_since_epoch())
        .count();
}

extern "C" int16_t dsp_dcBlockFilter(struct dcBlock *dcb, int16_t sample)
{
    (void) dcb;
    return sample;
}

static int failures;

#define CHECK(c, ...)                                                    \
    do {                                                                 \
        if (!(c)) {                                                      \
            failures++;                                                  \
            printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c);          \
            printf(__VA_ARGS__);                                         \
            printf("\n");                                                \
        }                                                                \
    } while (0)

/* --- Receiver (as tests/unit/dv_tx.cpp) ---------------------------- */

static double rrc(double t)
{
    const double a = 0.2;

    if (std::fabs(t) < 1e-9)
        return 1 - a + 4 * a / M_PI;
    if (std::fabs(std::fabs(t) - 1 / (4 * a)) < 1e-9)
        return a / std::sqrt(2.0) *
               ((1 + 2 / M_PI) * std::sin(M_PI / (4 * a)) +
                (1 - 2 / M_PI) * std::cos(M_PI / (4 * a)));
    return (std::sin(M_PI * t * (1 - a)) +
            4 * a * t * std::cos(M_PI * t * (1 + a))) /
           (M_PI * t * (1 - std::pow(4 * a * t, 2)));
}

static uint8_t slice(double v)
{
    return v > 2 ? 1 : v > 0 ? 0 : v > -2 ? 2 : 3;
}

static double level_of(uint8_t d)
{
    static const double lv[4] = { 1, 3, -1, -3 };

    return lv[d & 3];
}

static std::vector<uint8_t> receive(const std::vector<int16_t> &in)
{
    const double sps = 8000.0 / 4800.0;
    std::vector<double> x(in.size());
    const double a = 1.0 / (1.0 + 2.0 * M_PI * 40.0 / 8000.0);
    double px = 0, py = 0;

    for (size_t i = 0; i < in.size(); i++) {
        py = a * (py + in[i] - px);
        px = in[i];
        x[i] = py;
    }

    const size_t nsym = (size_t) (x.size() / sps) - 8;
    std::vector<uint8_t> best;
    double best_e = 1e9;

    for (int ph = 0; ph < 10; ph++) {
        std::vector<double> y(nsym);
        double peak = 0;

        for (size_t k = 0; k < nsym; k++) {
            double t = (k + ph / 10.0) * sps;
            long c = (long) t;
            double acc = 0;

            for (long m = c - 14; m <= c + 14; m++)
                if (m >= 0 && m < (long) x.size())
                    acc += x[(size_t) m] * rrc((t - (double) m) / sps);
            y[k] = acc;
            if (std::fabs(acc) > peak)
                peak = std::fabs(acc);
        }
        double unit = peak / 3, dc = 0, e2 = 0;
        std::vector<uint8_t> d(nsym);

        for (size_t k = 0; k < nsym; k++) {
            double v = (y[k] - dc) / unit;
            uint8_t s = slice(v);
            double e = v - level_of(s);

            d[k] = s;
            dc += e * unit / 32;
            unit += (std::fabs(v) - std::fabs(level_of(s))) * unit /
                    (32 * std::fabs(level_of(s)));
            if (k >= 64)
                e2 += e * e;
        }
        if (e2 < best_e) {
            best_e = e2;
            best = d;
        }
    }
    return best;
}

/* --- digiham's voice channel readers ------------------------------ */

static void dh_v1(const uint8_t *in, uint8_t out[9])
{
    memset(out, 0, 9);
    for (int k = 0; k < 36; k++)
        out[k / 4] |= (uint8_t) ((in[k] & 3) << (6 - 2 * (k % 4)));
}

/* digiham as released: '=' where '|=' was meant (ysf_phase.cpp:176) */
static void dh_v1_as_released(const uint8_t *in, uint8_t out[9])
{
    memset(out, 0, 9);
    for (int k = 0; k < 36; k++)
        out[k / 4] = (uint8_t) ((in[k] & 3) << (6 - 2 * (k % 4)));
}

static void dh_whitening(const uint8_t *input, uint8_t *output, int num)
{
    uint16_t wsr = 0x1c9;

    memset(output, 0, (size_t) (num + 7) / 8);
    for (int i = 0; i < num; i++) {
        int pos = i / 8;
        int shift = 7 - i % 8;
        bool wb = wsr & 1;

        output[pos] |= (uint8_t) ((input[pos] & (1 << shift)) ^ (wb << shift));
        wb = ((wsr >> 4) & 1) ^ wb;
        wsr = (uint16_t) (((wsr & 0x1fe) >> 1) | (wb << 8));
    }
}

/* 49 parameter bits, MSB first, before digiham's chip re-ordering */
static void dh_v2(const uint8_t *in, uint8_t voice[7])
{
    static const uint8_t maj[8] = { 0, 0, 0, 1, 0, 1, 1, 1 };
    uint8_t il[13] = { 0 }, wh[13] = { 0 }, tri[13] = { 0 };

    for (int k = 0; k < 52; k++)
        il[k / 4] |= (uint8_t) ((in[k] & 3) << (6 - 2 * (k % 4)));
    for (int k = 0; k < 104; k++) {
        int off = (k * 4) % 104 + k * 4 / 104;

        wh[k / 8] |= (uint8_t) (((il[off / 8] >> (7 - off % 8)) & 1)
                                << (7 - k % 8));
    }
    dh_whitening(wh, tri, 104);
    memset(voice, 0, 7);
    for (int i = 0; i < 27; i++) {
        int t = 0;

        for (int k = 0; k < 3; k++) {
            int b = i * 3 + k;

            t = (t << 1) | ((tri[b / 8] >> (7 - b % 8)) & 1);
        }
        voice[i / 8] |= (uint8_t) (maj[t] << (7 - i % 8));
    }
    for (int k = 0; k < 22; k++) {
        int ib = k + 81, ob = k + 27;

        voice[ob / 8] |= (uint8_t) (((tri[ib / 8] >> (7 - ib % 8)) & 1)
                                    << (7 - ob % 8));
    }
}

static void dh_vw(const uint8_t *in, uint8_t out[18])
{
    memset(out, 0, 18);
    for (int k = 0; k < 72; k++)
        out[k / 4] |= (uint8_t) ((in[k] & 3) << (6 - 2 * (k % 4)));
}

/* --- The call ------------------------------------------------------ */

struct Call {
    std::vector<int16_t> wave;
    unsigned sil_frames;
};

/*
 * As on the radio: every 100 ms five microphone frames, the encoder
 * runs until it has the next frame's five blocks, then one frame goes
 * out. The encoder here is never late: no frame may go out as silence.
 */
static Call ysf_call(int dt, const std::vector<int16_t> &pcm)
{
    rtxStatus_t st;
    Call c;
    std::vector<int16_t> buf(4096);
    size_t frames = pcm.size() / 160;
    size_t f = 0;

    memset(&st, 0, sizeof(st));
    dv_config_defaults(&st.dv, "F4ABC");
    st.dv.ysf_dt = (uint8_t) dt;
    memcpy(st.dv.ysf_src, "F4ABC     ", 10);
    memcpy(st.dv.ysf_dest, "ALL       ", 10);
    dv_link_reset(DV_KIND_YSF, 4800);
    /* headers */
    for (int h = 0; h < 2; h++) {
        size_t n = dv_link_tx(NULL, buf.data(), buf.size(), &st);
        c.wave.insert(c.wave.end(), buf.begin(), buf.begin() + n);
    }
    while (f + 5 <= frames) {
        for (int k = 0; k < 5; k++, f++)
            dv_link_push_mic(&pcm[f * 160]);
        while (dv_link_prime(&st))
            ;
        size_t n = dv_link_tx(NULL, buf.data(), buf.size(), &st);
        c.wave.insert(c.wave.end(), buf.begin(), buf.begin() + n);
    }
    dv_link_end();
    for (int k = 0; k < 6 && !dv_link_finished(); k++) {
        size_t n = dv_link_tx(NULL, buf.data(), buf.size(), &st);
        c.wave.insert(c.wave.end(), buf.begin(), buf.begin() + n);
    }
    size_t n = dv_link_tx_flush(buf.data(), 64);
    c.wave.insert(c.wave.end(), buf.begin(), buf.begin() + n);
    c.wave.resize(c.wave.size() + 400, 0);

    unsigned rx_sf, rx_drop, tx_sf, tx_sil;
    dv_link_stats(&rx_sf, &rx_drop, &tx_sf, &tx_sil);
    c.sil_frames = tx_sil;
    return c;
}

struct Rx {
    std::vector<int> dt;                    /* per communication frame */
    std::vector<std::vector<uint8_t>> vch;  /* per block, digiham bytes */
    unsigned v1_released_bad;               /* V/D1 blocks the release breaks */
};

static Rx read_frames(const std::vector<uint8_t> &dib)
{
    Rx r;
    size_t k = 0;

    r.v1_released_bad = 0;
    while (k + YSF_FRAME_DIBITS <= dib.size()) {
        uint8_t by[YSF_FRAME_BYTES];

        ysf_dibits_to_bytes(&dib[k], YSF_FRAME_DIBITS, by);
        if (ysf_sync_errors(by) > 2) {
            k++;
            continue;
        }
        ysf_fich f;
        uint8_t d[20], d2[20];
        unsigned dl;

        if (ysf_frame_decode(by, &f, d, d2, &dl) &&
            f.fi == YSF_FI_COMMUNICATION) {
            const uint8_t *pl = &dib[k + 20 + 100];

            r.dt.push_back(f.dt);
            for (int i = 0; i < 5; i++) {
                std::vector<uint8_t> v;

                if (f.dt == YSF_DT_VD_MODE1) {
                    uint8_t a[9], b[9];

                    dh_v1(pl + 36 + i * 72, a);
                    dh_v1_as_released(pl + 36 + i * 72, b);
                    if (memcmp(a, b, 9) != 0)
                        r.v1_released_bad++;
                    v.assign(a, a + 9);
                } else if (f.dt == YSF_DT_VD_MODE2) {
                    uint8_t a[7];

                    dh_v2(pl + 20 + i * 72, a);
                    v.assign(a, a + 7);
                } else if (f.dt == YSF_DT_VOICE_FR) {
                    uint8_t a[18];

                    dh_vw(pl + i * 72, a);
                    v.assign(a, a + 18);
                }
                r.vch.push_back(v);
            }
        }
        k += YSF_FRAME_DIBITS;
    }
    return r;
}

static void decode_block(int dt, const std::vector<uint8_t> &v, int16_t *pcm)
{
    if (dt == YSF_DT_VD_MODE1)
        mbe_decode(MBE_PLUS, v.data(), pcm);
    else if (dt == YSF_DT_VD_MODE2)
        mbe_decode_ambe49(v.data(), pcm);
    else
        mbe_decode_imbe_vw(v.data(), pcm);
}

static void write_wav(const std::string &path, const std::vector<int16_t> &x)
{
    FILE *f = fopen(path.c_str(), "wb");
    uint32_t n = (uint32_t) (x.size() * 2);
    uint32_t v;
    uint16_t s;

    if (f == NULL)
        return;
    fwrite("RIFF", 1, 4, f);
    v = 36 + n; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f);
    s = 1; fwrite(&s, 2, 1, f);
    s = 1; fwrite(&s, 2, 1, f);
    v = 8000; fwrite(&v, 4, 1, f);
    v = 16000; fwrite(&v, 4, 1, f);
    s = 2; fwrite(&s, 2, 1, f);
    s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&n, 4, 1, f);
    fwrite(x.data(), 2, x.size(), f);
    fclose(f);
}

/* Direct coding of the speech, without the link */
typedef std::vector<std::vector<uint8_t>> Blocks;

static Blocks code_direct(int dt, const std::vector<int16_t> &pcm)
{
    Blocks bits;

    for (size_t i = 0; i < pcm.size(); i += 160) {
        uint8_t b[18];

        memset(b, 0, sizeof(b));
        if (dt == YSF_DT_VD_MODE1) {
            mbe_encode(MBE_PLUS, &pcm[i], b);
            bits.emplace_back(b, b + 9);
        } else if (dt == YSF_DT_VD_MODE2) {
            mbe_encode_ambe49(&pcm[i], b);
            bits.emplace_back(b, b + 7);
        } else {
            mbe_encode_imbe_vw(&pcm[i], b);
            bits.emplace_back(b, b + 18);
        }
    }
    return bits;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s speech.raw [wav dir]\n", argv[0]);
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    std::vector<int16_t> pcm;
    int16_t s;

    if (f == NULL)
        return 2;
    while (fread(&s, 2, 1, f) == 1)
        pcm.push_back(s);
    fclose(f);
    pcm.resize(pcm.size() / 800 * 800);
    std::string dir = argc > 2 ? argv[2] : "";

    static const struct {
        int dt;
        const char *name;
    } modes[] = { { YSF_DT_VD_MODE1, "vd1" },
                  { YSF_DT_VD_MODE2, "dn" },
                  { YSF_DT_VOICE_FR, "vw" } };

    mbe_prepare_imbe_vw();
    for (const auto &m : modes) {
        /*
         * The encoders keep state from frame to frame: a first pass
         * brings them where the link run leaves them, so that the
         * direct coding and the link see the same encoder.
         */
        Call warm = ysf_call(m.dt, pcm);
        (void) warm;
        Blocks ref = code_direct(m.dt, pcm);
        Call c = ysf_call(m.dt, pcm);
        Rx r = read_frames(receive(c.wave));
        unsigned wrong_dt = 0;
        unsigned same = 0;
        unsigned bit_err = 0;
        std::vector<unsigned> per_bit(ref[0].size() * 8, 0);
        std::vector<int16_t> out(r.vch.size() * 160);

        for (int d : r.dt)
            wrong_dt += d != m.dt;
        size_t n = std::min(ref.size(), r.vch.size());
        for (size_t i = 0; i < n; i++) {
            same += r.vch[i] == ref[i];
            if (r.vch[i] != ref[i] && getenv("YSF_DEBUG"))
                printf("     block %zu differs\n", i);
            for (size_t b = 0; b < per_bit.size(); b++) {
                int x = (r.vch[i][b / 8] >> (7 - b % 8)) & 1;
                int y = (ref[i][b / 8] >> (7 - b % 8)) & 1;

                per_bit[b] += x != y;
                bit_err += x != y;
            }
        }
        for (size_t i = 0; i < r.vch.size(); i++)
            decode_block(m.dt, r.vch[i], &out[i * 160]);

        printf("%-3s: %zu voice frames, DT wrong %u, silence frames %u, "
               "blocks as coded %u/%zu, bit errors %u",
               m.name, r.dt.size(), wrong_dt, c.sil_frames, same, n,
               bit_err);
        if (m.dt == YSF_DT_VD_MODE1)
            printf(", blocks digiham 0.6 reads wrong %u/%zu",
                   r.v1_released_bad, r.vch.size());
        printf("\n");
        if (bit_err) {
            printf("     errors per bit:");
            for (size_t b = 0; b < per_bit.size(); b++)
                if (per_bit[b])
                    printf(" %zu:%u", b, per_bit[b]);
            printf("\n");
        }

        /* One frame of silence closes the voice */
        CHECK(r.dt.size() == pcm.size() / 800 + 1, "%zu frames", r.dt.size());
        CHECK(wrong_dt == 0, "%u", wrong_dt);
        CHECK(c.sil_frames == 0, "%u", c.sil_frames);
        /*
         * AMBE+2 (V/D1, DN) repeats bit for bit. The IMBE encoder of VW
         * does not quite repeat its state from one run to the next: one
         * block in a few hundred may differ by a bit.
         */
        if (m.dt == YSF_DT_VOICE_FR)
            CHECK(n == ref.size() && same + 2 >= n && bit_err <= 2,
                  "%u/%zu, %u bits", same, n, bit_err);
        else
            CHECK(n == ref.size() && same == n, "%u/%zu", same, n);
        if (!dir.empty()) {
            std::vector<int16_t> d(ref.size() * 160);

            for (size_t i = 0; i < ref.size(); i++)
                decode_block(m.dt, ref[i], &d[i * 160]);
            write_wav(dir + "/ysf_" + m.name + "_link.wav", out);
            write_wav(dir + "/ysf_" + m.name + "_direct.wav", d);
        }
    }
    printf(failures ? "FAILED (%d)\n" : "OK\n", failures);
    return failures ? 1 : 0;
}
