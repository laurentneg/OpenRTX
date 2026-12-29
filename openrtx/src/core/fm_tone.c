/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <string.h>
#include "core/fm_tone.h"

/*
 * dcsFlags: a mark on six bits, then one bit per side. Channels of older
 * firmware can hold anything in these bytes; without the mark, no DCS.
 */
#define DCS_MARK      0xB4u
#define DCS_MARK_MASK 0xFCu
#define DCS_RX_EN     0x01u
#define DCS_TX_EN     0x02u

const uint16_t ctcss_tone[CTCSS_FREQ_NUM] =
{
    670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035,
    1072, 1109, 1148, 1188, 1230, 1273, 1318, 1365, 1413, 1462, 1514, 1567,
    1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928,
    1966, 1995, 2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541
};

const uint16_t dcs_code[DCS_CODE_NUM] =
{
    0023, 0025, 0026, 0031, 0032, 0036, 0043, 0047, 0051, 0053, 0054, 0065,
    0071, 0072, 0073, 0074, 0114, 0115, 0116, 0122, 0125, 0131, 0132, 0134,
    0143, 0145, 0152, 0155, 0156, 0162, 0165, 0172, 0174, 0205, 0212, 0223,
    0225, 0226, 0243, 0244, 0245, 0246, 0251, 0252, 0255, 0261, 0263, 0265,
    0266, 0271, 0274, 0306, 0311, 0315, 0325, 0331, 0332, 0343, 0346, 0351,
    0356, 0364, 0365, 0371, 0411, 0412, 0413, 0423, 0431, 0432, 0445, 0446,
    0452, 0454, 0455, 0462, 0464, 0465, 0466, 0503, 0506, 0516, 0523, 0526,
    0532, 0546, 0565, 0606, 0612, 0624, 0627, 0631, 0632, 0654, 0662, 0664,
    0703, 0712, 0723, 0731, 0732, 0734, 0743, 0754
};

static bool is_dcs(fmToneType_t type)
{
    return type == FM_TONE_DCS_N || type == FM_TONE_DCS_I;
}

static uint8_t dcs_index(const fmInfo_t *fm, bool tx)
{
    uint8_t i = tx ? fm->txDcs : fm->rxDcs;

    if ((fm->dcsFlags & DCS_MARK_MASK) != DCS_MARK || i >= DCS_CODE_NUM)
        return 0;
    return i;
}

fmToneType_t fm_tone_type(const fmInfo_t *fm, bool tx)
{
    uint8_t bit = tx ? DCS_TX_EN : DCS_RX_EN;

    if (tx ? fm->txToneEn : fm->rxToneEn)
        return FM_TONE_CTCSS;
    if ((fm->dcsFlags & DCS_MARK_MASK) != DCS_MARK ||
        (fm->dcsFlags & bit) == 0 ||
        (tx ? fm->txDcs : fm->rxDcs) >= DCS_CODE_NUM)
        return FM_TONE_OFF;
    return (tx ? fm->txDcsInv : fm->rxDcsInv) ? FM_TONE_DCS_I
                                              : FM_TONE_DCS_N;
}

uint8_t fm_tone_index(const fmInfo_t *fm, bool tx)
{
    uint8_t tone = tx ? fm->txTone : fm->rxTone;

    if (is_dcs(fm_tone_type(fm, tx)))
        return dcs_index(fm, tx);
    return (tone < CTCSS_FREQ_NUM) ? tone : 0;
}

void fm_tone_set(fmInfo_t *fm, bool tx, fmToneType_t type, uint8_t index)
{
    uint8_t bit = tx ? DCS_TX_EN : DCS_RX_EN;
    bool ctcss = (type == FM_TONE_CTCSS);

    if (tx)
        fm->txToneEn = ctcss;
    else
        fm->rxToneEn = ctcss;
    if (ctcss)
    {
        if (index >= CTCSS_FREQ_NUM)
            index = 0;
        if (tx)
            fm->txTone = index;
        else
            fm->rxTone = index;
    }

    if ((fm->dcsFlags & DCS_MARK_MASK) != DCS_MARK)
    {
        /* Not ours: leave the bytes alone until a DCS code is set */
        if (!is_dcs(type))
            return;
        fm->rxDcs = 0;
        fm->rxDcsInv = 0;
        fm->txDcs = 0;
        fm->txDcsInv = 0;
        fm->dcsFlags = DCS_MARK;
    }
    if (!is_dcs(type))
    {
        fm->dcsFlags &= (uint8_t) ~bit;
        return;
    }
    if (index >= DCS_CODE_NUM)
        index = 0;
    if (tx)
    {
        fm->txDcs = index;
        fm->txDcsInv = (type == FM_TONE_DCS_I);
    }
    else
    {
        fm->rxDcs = index;
        fm->rxDcsInv = (type == FM_TONE_DCS_I);
    }
    fm->dcsFlags |= bit;
}

void fm_tone_clear(fmInfo_t *fm)
{
    memset(fm, 0, sizeof(*fm));
}

/* The value a side had with this type, for a side that changes type */
static uint8_t last_index(const fmInfo_t *fm, bool tx, fmToneType_t type)
{
    uint8_t tone = tx ? fm->txTone : fm->rxTone;

    if (is_dcs(type))
        return dcs_index(fm, tx);
    return (tone < CTCSS_FREQ_NUM) ? tone : 0;
}

void fm_tone_stepType(fmInfo_t *fm, bool tx, int dir, bool dcs)
{
    int n = dcs ? FM_TONE_TYPES : FM_TONE_DCS_N;
    int t = (int) fm_tone_type(fm, tx);

    if (t >= n)
        t = FM_TONE_OFF;
    t = (t + (dir > 0 ? 1 : n - 1)) % n;
    fm_tone_set(fm, tx, (fmToneType_t) t,
                last_index(fm, tx, (fmToneType_t) t));
}

void fm_tone_stepValue(fmInfo_t *fm, bool tx, int dir)
{
    fmToneType_t type = fm_tone_type(fm, tx);
    int n = is_dcs(type) ? DCS_CODE_NUM : CTCSS_FREQ_NUM;
    int i = fm_tone_index(fm, tx);

    if (type == FM_TONE_OFF)
        return;
    i = (i + (dir > 0 ? 1 : n - 1)) % n;
    fm_tone_set(fm, tx, type, (uint8_t) i);
}

void fm_tone_quickMode(fmInfo_t *fm, bool dcs)
{
    fmToneType_t rx = fm_tone_type(fm, false);
    fmToneType_t tx = fm_tone_type(fm, true);
    fmToneType_t type = (tx != FM_TONE_OFF) ? tx : rx;
    uint8_t sides = (uint8_t) (((tx != FM_TONE_OFF) ? 2 : 0) |
                               ((rx != FM_TONE_OFF) ? 1 : 0));

    if (sides == 3 && is_dcs(rx) != is_dcs(tx))
        sides = 0;
    else if (sides == 3)
    {
        sides = is_dcs(type) ? 0 : 1;
        type = FM_TONE_DCS_N;
        if (!dcs)
            sides = 0;
    }
    else
    {
        if (sides == 0)
            type = FM_TONE_CTCSS;
        sides++;
    }

    for (int side = 0; side < 2; side++)
    {
        bool is_tx = (side == 1);
        fmToneType_t t = (sides & (1 << side)) ? type : FM_TONE_OFF;

        fm_tone_set(fm, is_tx, t, last_index(fm, is_tx, t));
    }
}

void fm_tone_quickValue(fmInfo_t *fm, int dir)
{
    bool main = fm_tone_mainSide(fm);
    fmToneType_t type = fm_tone_type(fm, main);
    fmToneType_t other = fm_tone_type(fm, !main);

    if (type == FM_TONE_OFF)
    {
        /* Off: the CTCSS tone the next press of key 1 turns on */
        int i = (last_index(fm, true, FM_TONE_CTCSS) +
                 (dir > 0 ? 1 : CTCSS_FREQ_NUM - 1)) % CTCSS_FREQ_NUM;

        fm->txTone = (uint8_t) i;
        fm->rxTone = (uint8_t) i;
        return;
    }
    fm_tone_stepValue(fm, main, dir);
    if (is_dcs(type))
    {
        if (is_dcs(other))
            fm_tone_set(fm, !main, other, fm_tone_index(fm, main));
        else if (main)
            fm->rxDcs = fm->txDcs;
        else
            fm->txDcs = fm->rxDcs;
    }
    else if (main)
        fm->rxTone = fm->txTone;
    else
        fm->txTone = fm->rxTone;
}

bool fm_tone_mainSide(const fmInfo_t *fm)
{
    return fm_tone_type(fm, true) != FM_TONE_OFF ||
           fm_tone_type(fm, false) == FM_TONE_OFF;
}

void fm_tone_swap(fmInfo_t *fm)
{
    fmInfo_t was = *fm;

    fm->rxToneEn = was.txToneEn;
    fm->rxTone = was.txTone;
    fm->txToneEn = was.rxToneEn;
    fm->txTone = was.rxTone;
    if ((was.dcsFlags & DCS_MARK_MASK) != DCS_MARK)
        return;
    fm->rxDcs = was.txDcs;
    fm->rxDcsInv = was.txDcsInv;
    fm->txDcs = was.rxDcs;
    fm->txDcsInv = was.rxDcsInv;
    fm->dcsFlags = (uint8_t) (DCS_MARK |
                              ((was.dcsFlags & DCS_RX_EN) ? DCS_TX_EN : 0) |
                              ((was.dcsFlags & DCS_TX_EN) ? DCS_RX_EN : 0));
}

bool fm_tone_same(const fmInfo_t *a, const fmInfo_t *b)
{
    for (int side = 0; side < 2; side++)
    {
        bool tx = (side == 1);

        if (fm_tone_type(a, tx) != fm_tone_type(b, tx) ||
            fm_tone_value(a, tx) != fm_tone_value(b, tx))
            return false;
    }
    return true;
}

uint16_t fm_tone_value(const fmInfo_t *fm, bool tx)
{
    uint8_t i = fm_tone_index(fm, tx);

    switch (fm_tone_type(fm, tx))
    {
        case FM_TONE_CTCSS:
            return ctcss_tone[i];
        case FM_TONE_DCS_N:
            return dcs_code[i];
        case FM_TONE_DCS_I:
            return (uint16_t) (dcs_code[i] | FM_DCS_INVERTED);
        default:
            return 0;
    }
}

const char *fm_tone_typeName(fmToneType_t type)
{
    static const char *const names[] = { "Off", "CTCSS", "DCS N", "DCS I" };

    return (type < FM_TONE_TYPES) ? names[type] : names[FM_TONE_OFF];
}

void fm_tone_text(char *buf, size_t len, const fmInfo_t *fm, bool tx)
{
    fmToneType_t type = fm_tone_type(fm, tx);
    unsigned v = fm_tone_value(fm, tx);

    if (type == FM_TONE_OFF)
        sniprintf(buf, len, "-");
    else if (type == FM_TONE_CTCSS)
        sniprintf(buf, len, "%u.%u", v / 10u, v % 10u);
    else
        sniprintf(buf, len, "%03o%c", v & 0777u,
                 (type == FM_TONE_DCS_I) ? 'I' : 'N');
}

uint32_t dcs_codeword(uint16_t code, bool inverted)
{
    /* The nine bits of the code, then 100 above them */
    uint32_t data = 0x800u | (code & 0777u);
    uint32_t rem = data;

    /* Golay (23,12) parity, above the data as the BK4819 takes it */
    for (int i = 0; i < 12; i++)
    {
        rem <<= 1;
        if (rem & 0x1000u)
            rem ^= 0x08EAu;
    }
    data |= (rem & 0x0FFEu) << 11;
    return inverted ? data ^ 0x7FFFFFu : data;
}
