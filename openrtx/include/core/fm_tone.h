/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FM_TONE_H
#define FM_TONE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Radios whose driver sends and decodes DCS */
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
#define FM_HAS_DCS true
#else
#define FM_HAS_DCS false
#endif

/** Number of standard DCS codes. */
#define DCS_CODE_NUM 104

/** The codes, as the numbers their octal digits write (023 is 023). */
extern const uint16_t dcs_code[DCS_CODE_NUM];

/** What a channel sends or waits for below the voice. */
typedef enum
{
    FM_TONE_OFF = 0,
    FM_TONE_CTCSS,
    FM_TONE_DCS_N,    //< DCS, normal polarity
    FM_TONE_DCS_I,    //< DCS, inverted polarity
    FM_TONE_TYPES
}
fmToneType_t;

/** Added to the code in rtxStatus_t rxTone / txTone: inverted polarity. */
#define FM_DCS_INVERTED 0x200u

/*
 * RX and TX are set apart; tx picks the side in all the functions below.
 *
 * CTCSS stays where it always was (fmInfo_t rxToneEn...). DCS uses three
 * bytes of the same union that an older firmware ignores: it takes such
 * a channel as one without a tone. A CTCSS tone enabled wins over DCS,
 * so a channel changed by an older firmware or Studio is right too.
 */
fmToneType_t fm_tone_type(const fmInfo_t *fm, bool tx);

/** Index of the value, in ctcss_tone[] or dcs_code[] as the type says. */
uint8_t fm_tone_index(const fmInfo_t *fm, bool tx);

/** Set the type and the value. Off keeps the values for the next time. */
void fm_tone_set(fmInfo_t *fm, bool tx, fmToneType_t type, uint8_t index);

/** No tone and no stale value, RX and TX. */
void fm_tone_clear(fmInfo_t *fm);

/** Next (dir > 0) or previous type, round. DCS only where dcs is true. */
void fm_tone_stepType(fmInfo_t *fm, bool tx, int dir, bool dcs);

/** Next or previous value of the type, round. Nothing when Off. */
void fm_tone_stepValue(fmInfo_t *fm, bool tx, int dir);

/**
 * Quick key: Off, then CTCSS on RX, TX, both, then the same with DCS.
 * RX and TX set to different types go back to Off.
 */
void fm_tone_quickMode(fmInfo_t *fm, bool dcs);

/** Quick keys: the value up or down, the same for RX and TX. */
void fm_tone_quickValue(fmInfo_t *fm, int dir);

/** The side the short displays show: TX when it has a tone, else RX. */
bool fm_tone_mainSide(const fmInfo_t *fm);

/** Reverse: the tones of RX and TX exchanged. */
void fm_tone_swap(fmInfo_t *fm);

/** True when both give the same tones to the radio. */
bool fm_tone_same(const fmInfo_t *a, const fmInfo_t *b);

/** Value for rtxStatus_t: 0.1 Hz, or the DCS code and its polarity. */
uint16_t fm_tone_value(const fmInfo_t *fm, bool tx);

/** "Off", "CTCSS", "DCS N" or "DCS I". */
const char *fm_tone_typeName(fmToneType_t type);

/** The value alone: "88.5", "023N", or "-" when Off. */
void fm_tone_text(char *buf, size_t len, const fmInfo_t *fm, bool tx);

/**
 * The 23 bits sent for a DCS code: Golay parity, the fixed 100 and the
 * nine bits of the code, all inverted for the inverted polarity.
 */
uint32_t dcs_codeword(uint16_t code, bool inverted);

#ifdef __cplusplus
}
#endif

#endif /* FM_TONE_H */
