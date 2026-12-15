/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * P25 transmit audio, end to end, with the real vocoder (mbevocoder,
 * fetched by the C62 build): a 1 kHz tone through mbe_encode_imbe_p25,
 * P25Tx frames, dv_link's C4FM modem, 8 to 48 kHz, the receiver, then
 * the IMBE decoder fed as DmrSpeech feeds it. The tone must come out.
 * Not part of the meson tests (no mbevocoder there): run
 * scripts/c62/p25_audio_test.sh after a C62 build.
 */
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
extern "C" {
#include "protocols/mbe_codec.h"
#include "protocols/P25/P25Link.h"
#include "protocols/P25/P25Tx.h"
#include "protocols/YSF/ysf_modem.h"
#include <mbelib-neo/mbelib.h>
}
static std::vector<std::vector<uint8_t>> rxv;
static void onEv(void *, const p25Event *e)
{
    if (e->type == P25_EV_VOICE)
        rxv.emplace_back(e->u.voice.bits, e->u.voice.bits + P25_IMBE_BITS);
}
static const unsigned len[8] = {23, 23, 23, 23, 15, 15, 15, 7};
static double goertzel(const short *x, int n, double f)
{
    double w = 2 * M_PI * f / 8000, c = 2 * cos(w), s1 = 0, s2 = 0;
    for (int i = 0; i < n; i++) { double s = x[i] + c * s1 - s2; s2 = s1; s1 = s; }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}
static int failures;

static void check(bool ok, const char *what)
{
    if (!ok) {
        printf("FAILED: %s\n", what);
        failures++;
    }
}

/* Decoded frames: their tone share, ECC errors and muted frames */
struct Result {
    double share, rms;
    long errs, mutes;
};

static Result decode(const std::vector<std::vector<uint8_t>> &v,
                     const char *what, double f)
{
    mbe_parms cur, prev, enh;
    mbe_initMbeParms(&cur, &prev, &enh);
    double tone = 0, all = 0; long errs = 0, mutes = 0;
    for (size_t n = 0; n < v.size(); n++) {
        char fr[8][23]; char d[88]; short out[160]; mbe_process_result r;
        memset(fr, 0, sizeof fr); memset(&r, 0, sizeof r);
        unsigned k = 0;
        for (int i = 0; i < 8; i++)
            for (unsigned j = 0; j < len[i]; j++) fr[i][len[i] - 1 - j] = v[n][k++] & 1;
        mbe_processImbe7200x4400Frame(out, &r, fr, d, &cur, &prev, &enh);
        errs += r.total_errors; if (r.flags & 0xC0) mutes++;
        if (n < 4) continue;
        double e = 0; for (int i = 0; i < 160; i++) e += (double)out[i] * out[i];
        all += e; tone += goertzel(out, 160, f) * 2 / 160;
    }
    Result res = { all > 0 ? tone / all : 0,
                   sqrt(all / ((v.size() - 4) * 160.0)), errs, mutes };
    printf("%s: %zu frames, ecc errs %ld, muted %ld, rms %.0f, "
           "tone share %.2f\n", what, v.size(), errs, mutes, res.rms,
           res.share);
    return res;
}
int main()
{
    if (mbe_prepare_imbe_vw() != 0) { puts("no encoder"); return 1; }
    const double f = 1000;
    std::vector<std::vector<uint8_t>> tx;
    for (int n = 0; n < 36; n++) {
        int16_t pcm[160]; uint8_t b[P25_IMBE_BITS];
        for (int i = 0; i < 160; i++) pcm[i] = (int16_t)(8000 * sin(2 * M_PI * f * (n * 160 + i) / 8000));
        if (mbe_encode_imbe_p25(pcm, b) != 0) { puts("encode failed"); return 1; }
        tx.emplace_back(b, b + P25_IMBE_BITS);
    }
    Result d = decode(tx, "direct", f);
    check(d.errs == 0 && d.mutes == 0, "direct: clean frames");
    check(d.share > 0.7 && d.rms > 1000, "direct: the tone");
    /* frames, the radio's modem, 8->48 kHz, the receiver */
    std::vector<uint8_t> sym; uint8_t buf[P25_FRAME_MAX]; uint8_t lc[9];
    p25Tx_lcGroup(10200, 2080000, 0, lc);
    unsigned m = p25Tx_hdu(0x293, 10200, 0, NULL, buf); sym.insert(sym.end(), buf, buf + m);
    for (int s = 0; s < 4; s++) {
        uint8_t v[P25_LDU_VOICE][P25_IMBE_BITS];
        for (int i = 0; i < 9; i++) memcpy(v[i], tx[s * 9 + i].data(), P25_IMBE_BITS);
        m = (s & 1) ? p25Tx_ldu2(0x293, NULL, v, buf) : p25Tx_ldu1(0x293, lc, v, buf);
        sym.insert(sym.end(), buf, buf + m);
    }
    m = p25Tx_tdu(0x293, buf); sym.insert(sym.end(), buf, buf + m);
    ysf_mod md; ysf_mod_init(&md, (23000 * 256 / 2700) * 1800 / 2700); ysf_mod_set_pulse(&md, YSF_PULSE_P25);
    std::vector<int16_t> s8; int16_t o[16];
    for (int i = 0; i < 200; i++) { size_t k = ysf_mod_dibit(&md, (uint8_t)(i & 1 ? 1 : 3), o); s8.insert(s8.end(), o, o + k); }
    for (uint8_t d : sym) { size_t k = ysf_mod_dibit(&md, d, o); s8.insert(s8.end(), o, o + k); }
    size_t k = ysf_mod_flush(&md, o); s8.insert(s8.end(), o, o + k); s8.insert(s8.end(), 4000, 0);
    std::vector<int16_t> s48(s8.size() * 6, 0); const int half = 48;
    for (size_t q = 0; q < s48.size(); q++) {
        double acc = 0, t = q / 6.0; long c0 = (long)t;
        for (long i = c0 - half; i <= c0 + half; i++) {
            if (i < 0 || i >= (long)s8.size()) continue;
            double x = t - i, fc = 3400.0 / 8000.0 * 2;
            double sn = (x == 0) ? fc : sin(M_PI * fc * x) / (M_PI * x);
            acc += s8[i] * sn * (0.5 + 0.5 * cos(M_PI * x / (half + 1)));
        }
        s48[q] = (int16_t)(acc / 6);
    }
    static p25Link l; p25Link_init(&l, onEv, NULL);
    for (size_t i = 0; i < s48.size(); i += 1440) p25Link_process(&l, &s48[i], (unsigned)std::min<size_t>(1440, s48.size() - i));
    long be = 0; for (size_t i = 0; i < rxv.size() && i < tx.size(); i++) for (int j = 0; j < P25_IMBE_BITS; j++) be += rxv[i][j] != tx[i][j];
    printf("air: %zu voice frames received, %ld bit errors\n", rxv.size(), be);
    check(rxv.size() == tx.size() && be == 0, "air: every voice bit");
    Result a = decode(rxv, "air", f);
    check(a.share > 0.7 && a.rms > 1000, "air: the tone");
    std::vector<std::vector<uint8_t>> sil;
    for (int n = 0; n < 12; n++) { int16_t z[160] = {0}; uint8_t b[P25_IMBE_BITS]; mbe_encode_imbe_p25(z, b); sil.emplace_back(b, b + P25_IMBE_BITS); }
    Result q = decode(sil, "silence", f);
    check(q.errs == 0 && q.rms < 100, "silence: quiet, clean");
    std::vector<std::vector<uint8_t>> zero(12, std::vector<uint8_t>(P25_IMBE_BITS, 0));
    decode(zero, "all-zero bits (no encoder)", f);
    puts(failures ? "P25 audio loop FAILED" : "P25 audio loop OK");
    return failures ? 1 : 0;
}
