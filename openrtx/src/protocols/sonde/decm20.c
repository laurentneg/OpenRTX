/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * M20 soft-decision decoder (radiosonde_auto_rx m20mod softin).
 *
 * Ported from the Sonde M20 overlay of the UV-K1/K5 v3 firmware
 * (uv-k1-k5v3-firmware-custom, App/apps/sondem20/decm20.c and
 * sondem20_app.c, Apache-2.0, by Armel FAUVEAU F4HWN). The decoder is the
 * same; the sample rate is DECM20_SAMPLE_RATE (5 samples a chip at
 * 48 kHz, 2 on the UV-K5), and the thermistor tables and the sensor
 * conversions of the app are here as plain C (scripts/gen_m20_ntc.py).
 *
 * Search: correlate the 32-chip rawheader, then softin the next 32 chips
 * to 0x4520/0x4320. An inverted audio chain only flips the first softin
 * bit, so the polarity is the MSB of that word. Timing: chip boundaries
 * fall mid-sample, decm20_push splits the sample and pulls the phase
 * from interpolated zero crossings. The DC mean is frozen while a frame
 * comes, so a bias drift does not spoil the late bits.
 */

#include "protocols/sonde/decm20.h"

#define FS DECM20_SAMPLE_RATE
#define SPB_Q8 ((int32_t)((FS << 8) / M20_BAUD))
#define MEAN_SH 6
#define CHIP_MSK ((uint8_t)(M20_CHIP_N - 1u))
enum { ST_SRCH = 0, ST_DATA = 1, ST_DONE = 2 };

#define RAW_HDR 0x99994C99u /* "10011001100110010100110010011001" */

/* Words throughout, the byte ranges kept by masks: no uxtb per step. */
static uint16_t checkM10(const uint8_t *msg, unsigned len)
{
    unsigned c = 0;
    for (unsigned i = 0; i < len; i++) {
        unsigned b = msg[i];
        b = ((b >> 1) | (b << 7)) & 0xFFu;
        b ^= b >> 2;
        unsigned t6 = (c ^ (c >> 2) ^ (c >> 4)) & 1u;
        unsigned t7 = ((c >> 1) ^ (c >> 3) ^ (c >> 5)) & 1u;
        unsigned t = (c & 0x3Fu) | (t6 << 6) | (t7 << 7);
        unsigned s = (c >> 7) & 0xFFu;
        s ^= s >> 2;
        c = ((c & 0xFFu) << 8) | (b ^ t ^ s);
    }
    return (uint16_t)c;
}

static uint32_t be(const uint8_t *p, unsigned n)
{
    uint32_t v = 0;
    while (n--)
        v = (v << 8) | *p++;
    return v;
}

/* 1e-6 degree to centi-arcseconds: x 0.36 = 9 / 25 (u 9 < 2^32 up to 180 deg). */
static int32_t u1e6ToCas(const uint8_t *p)
{
    int32_t v = (int32_t)be(p, 4);
    int32_t neg = v < 0;
    uint32_t u = (uint32_t)(neg ? -v : v);
    uint32_t as = u * 9u / 25u;
    return neg ? -(int32_t)as : (int32_t)as;
}

static int16_t softOf(int32_t integ)
{
    int32_t v = integ >> 8;
    if (v > 32767)
        v = 32767;
    if (v < -32767)
        v = -32767;
    return (int16_t)v;
}

/* Rawheader soft match, either polarity. Radio AF weak → ~60% ratio. */
static bool hdrOk(const int16_t *ch, unsigned base)
{
    int32_t s = 0;
    uint32_t e = 0;
    for (unsigned i = 0; i < 32u; i++) {
        int32_t c = ch[(base + i) & CHIP_MSK];
        e += (uint32_t)(c >= 0 ? c : -c);
        if ((RAW_HDR >> (31u - i)) & 1u)
            s += c;
        else
            s -= c;
    }
    if (s < 0)
        s = -s;
    return e > 120u && (uint32_t)s * 5u > e * 3u;
}

/* Softin 32 chips → 16-bit word; *prev_out = last Manchester bit.
 * Inverted polarity only flips the first bit (prev starts at 0). */
static uint16_t softWord(const int16_t *ch, unsigned base, uint8_t *prev_out)
{
    uint16_t w = 0;
    uint8_t prev = 0;
    for (unsigned i = 0; i < 16u; i++) {
        int32_t s1 = ch[(base + i * 2u) & CHIP_MSK];
        int32_t s2 = ch[(base + i * 2u + 1u) & CHIP_MSK];
        uint8_t man = (s2 >= s1) ? 1u : 0u;
        w = (uint16_t)((w << 1) | (prev == man ? 1u : 0u));
        prev = man;
    }
    *prev_out = prev;
    return w;
}

static void putBit(decm20_t *d, uint8_t bit)
{
    if (d->nbit >= d->needBits)
        return;
    /* Clear each body byte when its first bit arrives instead of pausing at lock. */
    if (!(d->nbit & 7u))
        d->frm[d->nbit >> 3] = 0;
    if (bit)
        d->frm[d->nbit >> 3] |= (uint8_t)(1u << (7u - (d->nbit & 7u)));
    d->nbit++;
}

static void emitChip(decm20_t *d, int16_t soft)
{
    if (d->state == ST_SRCH) {
        uint8_t prev;
        uint16_t w;
        d->chips[d->cpos] = soft;
        d->cpos = (uint8_t)((d->cpos + 1u) & CHIP_MSK);
        if (d->nfill < 64u) {
            d->nfill++;
            return;
        }
        /* oldest 32 = rawheader, newest 32 = first 16 softin bits */
        if (!hdrOk(d->chips, d->cpos))
            return;
        w = softWord(d->chips, (uint8_t)(d->cpos + 32u) & CHIP_MSK, &prev);
        d->inv = (uint8_t)(w >> 15);
        w &= 0x7FFFu;
        if (w != 0x4520u && w != 0x4320u)
            return;
        d->frm[0] = (uint8_t)(w >> 8);
        d->frm[1] = 0x20u;
        d->nbit = 16u;
        d->needBits = (uint16_t)((d->frm[0] + 1u) * 8u);
        d->prev = (uint8_t)(prev ^ d->inv);
        d->state = ST_DATA;
        return;
    }
    if (++d->guard > (uint16_t)(d->needBits * 3u + 64u)) {
        d->state = ST_DONE;
        return;
    }
    {
        int32_t c = d->inv ? -(int32_t)soft : (int32_t)soft;
        uint8_t man;
        if (!d->half) {
            d->h1 = c;
            d->half = 1u;
            return;
        }
        d->half = 0;
        man = (c >= d->h1) ? 1u : 0u;
        putBit(d, d->prev == man ? 1u : 0u);
        d->prev = man;
        if (d->nbit >= d->needBits)
            d->state = ST_DONE;
    }
}

void decm20_init(decm20_t *d)
{
    uint8_t *p = (uint8_t *)d;
    for (unsigned i = 0; i < sizeof *d; i++)
        p[i] = 0;
    d->meanQ8 = -1;
    d->ph = SPB_Q8 / 2;
}

void decm20_rearm(decm20_t *d)
{
    int32_t mean = d->meanQ8;
    decm20_init(d);
    d->meanQ8 = mean;
}

bool decm20_busy(const decm20_t *d)
{
    return d->state == ST_DATA;
}

bool decm20_push(decm20_t *d, uint16_t sample)
{
    int32_t xq, e;
    uint8_t s;

    if (d->state == ST_DONE)
        return true;

    xq = (int32_t)sample << 8;
    if (d->meanQ8 < 0)
        d->meanQ8 = xq;
    e = xq - d->meanQ8;
    if (d->state != ST_DATA)
        d->meanQ8 += (e + (1 << (MEAN_SH - 1))) >> MEAN_SH;
    /* ph: Q8 offset to the next chip boundary from this sample's start. */
    s = e > 0 ? 1u : 0u;
    if (s != d->sign) {
        uint32_t a = (uint32_t)(d->pe < 0 ? -d->pe : d->pe);
        uint32_t b = (uint32_t)(e < 0 ? -e : e);
        int32_t err = (int32_t)((a << 8) / (a + b + 1u)) - 128 - d->ph;
        if (err < -(SPB_Q8 / 2))
            err += SPB_Q8;
        d->ph += err >> 3;
        d->sign = s;
    }
    d->pe = e;
    if (d->ph < 256) {
        int32_t part = (e * (d->ph < 0 ? 0 : d->ph)) >> 8;
        int16_t chip = softOf(d->integ + part);
        d->integ = e - part;
        d->ph += SPB_Q8 - 256;
        emitChip(d, chip);
        return d->state == ST_DONE;
    }
    d->integ += e;
    d->ph -= 256;
    return false;
}

static char *dig(char *o, uint32_t v, uint32_t div)
{
    for (; div; div /= 10u)
        *o++ = (char)('0' + (v / div) % 10u);
    return o;
}

static uint32_t isqrt32(uint32_t n)
{
    uint32_t root = 0, bit = 1u << 30;
    while (bit > n)
        bit >>= 2;
    while (bit) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else
            root >>= 1;
        bit >>= 2;
    }
    return root;
}

/* Compass bearing of the (east, north) vector, whole degrees 0..359: the
 * octant folded, then atan(t) ~ 45 t + 15.6 t (1 - t) degrees for
 * t = min / max in [0, 1] (within 0.3 degree before rounding). */
static uint16_t bearing(int32_t e, int32_t n)
{
    uint32_t ae = (uint32_t)(e < 0 ? -e : e), an = (uint32_t)(n < 0 ? -n : n);
    uint32_t mn = ae < an ? ae : an, mx = ae < an ? an : ae;
    uint32_t t, a;
    if (!mx)
        return 0;
    t = (mn << 12) / mx; /* Q12 */
    a = (450u * t + ((156u * t * (4096u - t)) >> 12) + 2048u)
     >> 12;              /* 0.1 deg */
    if (ae > an)
        a = 900u - a;    /* from north, within the quadrant */
    if (n < 0)
        a = 1800u - a;
    if (e < 0)
        a = 3600u - a;
    a = (a + 5u) / 10u;
    return (uint16_t)(a >= 360u ? 0u : a);
}

bool decm20_parse(decm20_t *d, sonde_info_t *out)
{
    const uint8_t *f = d->frm;
    uint8_t pc = (uint8_t)(f[0] - 1u);
    uint32_t v;

    if (pc >= M20_FRAME_LEN - 1u || be(f + pc, 2) != checkM10(f, pc))
        return false;
    /* SN "YMM-n-bnnnn" as auto_rx get_SN, from LE 24-bit at 0x12 */
    {
        uint32_t sn = f[0x12] | ((uint32_t)f[0x13] << 8)
                    | ((uint32_t)f[0x14] << 16);
        uint8_t ym = (uint8_t)(sn & 0x7Fu);
        char *o = dig(out->id, ym / 12u, 1u);
        o = dig(o, ym % 12u + 1u, 10u);
        *o++ = '-';
        o = dig(o, ((sn >> 7) & 7u) + 1u, 1u);
        *o++ = '-';
        o = dig(o, (sn >> 23) & 1u, 1u);
        o = dig(o, (sn >> 10) & 0x1FFFu, 1000u);
        *o = 0;
    }
    out->flags = SONDE_HAS_ID | SONDE_HAS_ALT;
    out->latS = u1e6ToCas(f + 0x1C);
    out->lonS = u1e6ToCas(f + 0x20);
    if (out->latS || out->lonS)
        out->flags |= SONDE_HAS_POS;
    /* GPS velocity east / north / up, int16 big-endian in cm/s
     * (mXXmod pos_GPSvE / vN / vU): only with a position, as M10 and RS41 do,
     * so a frame sent before the first fix shows no speed or heading. */
    if (out->flags & SONDE_HAS_POS) {
        int32_t ve = (int16_t)be(f + 0x0B, 2), vn = (int16_t)be(f + 0x0D, 2);
        out->vs_dm = (int16_t)((int16_t)be(f + 0x18, 2) / 10);
        /* A byte, saturated: up to 463 m/s encodable, far beyond any balloon. */
        const uint32_t hs =
            (isqrt32((uint32_t)ve * (uint32_t)ve + (uint32_t)vn * (uint32_t)vn)
             + 50u)
            / 100u;
        out->hs_ms = (uint8_t)(hs > 255u ? 255u : hs);
        const uint16_t hdg = bearing(ve, vn);
        out->hdg = (uint8_t)hdg;
        out->flags |= (uint8_t)(SONDE_HAS_VEL | (hdg >> 8) * SONDE_HDG_256);
    }
    v = be(f + 0x08, 3);
    if (v & 0x800000u)
        v |= 0xFF000000u;
    out->alt_m = (int32_t)v / 100;
    out->tRaw = (uint16_t)(f[0x04] | (f[0x05] << 8));
    /* Humidity (m20mod get_RH): x = 6.5 (rh_cal + 80000) / (humval + 80000)
     * / k, k from the RH sensor NTC (0x06, LE). Here the ratio, Q11 (13 x
     * 145535 << 10 fits 32 bits); the app divides by k (its NTC table) and
     * applies the cubic. humval (0x02, LE) from 48000 up is no reading. */
    v = f[0x02] | ((uint32_t)f[0x03] << 8);
    if (v < 48000u) {
        out->rhQ11 =
            (uint16_t)((13u * ((f[0x2F] | ((uint32_t)f[0x30] << 8)) + 80000u)
                        << 10)
                       / (v + 80000u));
        out->tuRaw = (uint16_t)(f[0x06] | (f[0x07] << 8));
        out->flags |= SONDE_HAS_RH;
    }
    return true;
}

/* Thermistor ADC every 5 C from -120 C (scripts/gen_m20_ntc.py). */
#define NTC_N 37u
#define NTC_OFS10 1200
#define NO_T (-32768)

static const uint16_t ntc_tab[4][NTC_N] = {
    {
        4094, 4094, 4093, 4091, 4089, 4086, 4081, 4074, 4065, 4051,
        4032, 4006, 3971, 3925, 3866, 3791, 3698, 3584, 3449, 3293,
        3115, 2920, 2710, 2490, 2267, 2044, 1829, 1624, 1433, 1259,
        1101, 960,  835,  726,  631,  548,  476,
    },
    {
        3685, 3684, 3682, 3679, 3673, 3666, 3654, 3637, 3614, 3581,
        3536, 3476, 3398, 3299, 3176, 3027, 2854, 2658, 2444, 2219,
        1989, 1762, 1544, 1341, 1155, 990,  845,  718,  610,  518,
        440,  374,  318,  271,  232,  198,  170,
    },
    {
        3290, 3276, 3254, 3221, 3170, 3096, 2993, 2854, 2675, 2458,
        2208, 1937, 1660, 1393, 1148, 933,  750,  599,  477,  379,
        302,  240,  192,  154,  124,  101,  82,   67,   55,   46,
        38,   32,   27,   22,   19,   16,   14,
    },
    {
        4095, 4094, 4093, 4092, 4089, 4084, 4076, 4063, 4043, 4011,
        3965, 3898, 3805, 3680, 3518, 3316, 3077, 2805, 2512, 2211,
        1914, 1633, 1378, 1152, 958,  793,  655,  541,  447,  371,
        308,  257,  215,  181,  152,  129,  110,
    },
};

/* ADC to 0.1 C through one table row, NO_T off the table. */
static int32_t ntc(unsigned a, unsigned row)
{
    const uint16_t *tab = ntc_tab[row];

    for (unsigned i = 0; i + 1u < NTC_N; i++)
        if (a <= tab[i] && a > tab[i + 1u])
            return (int32_t)(i * 50u) - NTC_OFS10
                 + 50 * (int32_t)(tab[i] - a) / (int32_t)(tab[i] - tab[i + 1u]);
    return NO_T;
}

/* Main NTC (m20mod get_Temp): the range in bits 12..13. */
static void m20Temp(sonde_info_t *in)
{
    unsigned a = in->tRaw, sc = 0;

    if (a > 8191u) {
        sc = 2;
        a -= 8192u;
    } else if (a > 4095u) {
        sc = 1;
        a -= 4096u;
    }
    int32_t t = ntc(a, sc);
    if (t != NO_T) {
        in->temp_c10 = (int16_t)t;
        in->flags |= SONDE_HAS_TEMP;
    }
}

/* The m20mod cubic 10.087 x^3 - 211.62 x^2 + 1388.2 x - 2797 rewritten
 * around x = 6.5 (u = x - 6.5, Q11), coefficients in 0.1 %RH x 16. */
#define RH_X0 13312
#define RH_K3 1614
#define RH_K2 (-2388)
#define RH_K1 (-13493)
#define RH_K0 8880

/* Whole %RH (m20mod get_RH), -1 without a reading. */
static int32_t m20Rh(const sonde_info_t *in)
{
    int32_t tu = ntc(in->tuRaw, 3);

    if (tu == NO_T)
        tu = (in->flags & SONDE_HAS_TEMP) ? in->temp_c10 : 250;
    uint32_t k16 = (uint32_t)(65536 - (((tu - 250) * 15569) >> 12));
    int32_t u = (int32_t)(((uint32_t)in->rhQ11 << 16) / k16) - RH_X0;
    int32_t r = ((RH_K3 * u) >> 11) + RH_K2;
    r = ((r * u) >> 11) + RH_K1;
    r = (((r * u) >> 11) + RH_K0) >> 4;
    if (r <= -200 || r >= 1200)
        return -1;
    if (r < 0)
        r = 0;
    if (r > 1000)
        r = 1000;
    return (r + 5) / 10;
}

void decm20_sensors(sonde_info_t *in)
{
    m20Temp(in);
    in->rh = 255;
    if (in->flags & SONDE_HAS_RH) {
        int32_t rh = m20Rh(in);

        in->rh = (uint8_t)(rh < 0 ? 255 : rh);
    }
}
