/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * DMR (ETSI TS 102 361-1) layer 2 for a single radio: burst layout, sync
 * words, slot type, EMB, BPTC(196,96), full LC with RS(12,9), embedded
 * LC and the three AMBE+2 frames of a voice burst.
 *
 * A burst is handled as 264 bits, one bit per byte, in air order:
 *
 *    0..107   payload (voice frame 1 and half of frame 2, or BPTC)
 *  108..155   sync, or EMB + embedded signalling
 *  156..263   payload
 *
 * Dibits are the YSF / NXDN ones (01 = +3, 00 = +1, 10 = -1, 11 = -3),
 * so the C4FM modem carries DMR unchanged at 4800 symbols/s.
 */

#ifndef DMR_H
#define DMR_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    DMR_BURST_BITS   = 264,
    DMR_BURST_DIBITS = 132,
    DMR_CACH_DIBITS  = 12,
    DMR_SLOT_DIBITS  = 144,    /* CACH + burst: 30 ms */
    DMR_FRAME_DIBITS = 288,    /* both slots: 60 ms */
    DMR_SYNC_DIBITS  = 24,
    DMR_SYNC_AT      = 54      /* first sync dibit within the burst */
};

/* Sync word types. Odd values are voice, even values data. */
enum dmr_sync {
    DMR_SYNC_NONE = 0,
    DMR_SYNC_BS_VOICE,
    DMR_SYNC_BS_DATA,
    DMR_SYNC_MS_VOICE,
    DMR_SYNC_MS_DATA,
    DMR_SYNC_TS1_VOICE,
    DMR_SYNC_TS1_DATA,
    DMR_SYNC_TS2_VOICE,
    DMR_SYNC_TS2_DATA,
    DMR_SYNC_COUNT
};

static inline int dmr_sync_is_voice(int s)
{
    return (s & 1) != 0;
}

/* Data types of the slot type field */
enum {
    DMR_DT_PI_HEADER   = 0,
    DMR_DT_LC_HEADER   = 1,
    DMR_DT_TERMINATOR  = 2,
    DMR_DT_CSBK        = 3,
    DMR_DT_DATA_HEADER = 6,
    DMR_DT_IDLE        = 9
};

/* Full link control opcodes (FLCO) */
enum {
    DMR_FLCO_GROUP   = 0,
    DMR_FLCO_PRIVATE = 3
};

/* Link control: 72 bits */
typedef struct {
    uint8_t flco;      /* 6 bits */
    uint8_t fid;
    uint8_t options;
    uint32_t dst;      /* 24 bits */
    uint32_t src;      /* 24 bits */
} dmr_lc;

/* RS(12,9) masks of the two full LC carriers */
enum { DMR_MASK_LC_HEADER = 0x96, DMR_MASK_TERMINATOR = 0x99 };

/**
 * \brief Match the 24 dibits of a sync slot against every DMR sync word.
 *
 * @param d: 24 dibits.
 * @param max_err: largest number of bit errors accepted.
 * @param err: bit errors of the match, may be NULL.
 * @return the dmr_sync type, DMR_SYNC_NONE when nothing matches.
 */
int dmr_sync_match(const uint8_t *d, int max_err, int *err);

/**
 * \brief Write the 48 bits of a sync word into a burst.
 */
void dmr_sync_put(uint8_t *burst, int type);

/**
 * \brief Timeslot of the burst that follows a CACH (repeater stream).
 *
 * @param d: the 12 CACH dibits.
 * @return 0 for TS1, 1 for TS2, -1 when the TACT does not check.
 */
int dmr_cach_slot(const uint8_t *d);

/**
 * \brief Write the slot number dmr_cach_slot() reads into 12 dibits;
 * their other bits stay.
 *
 * @param d: the 12 dibits before a burst.
 * @param slot: 0 for TS1, 1 for TS2.
 */
void dmr_cach_put(uint8_t *d, int slot);

void dmr_dibits_to_bits(const uint8_t *d, size_t ndibits, uint8_t *bits);
void dmr_bits_to_dibits(const uint8_t *bits, size_t ndibits, uint8_t *d);

/**
 * \brief Golay(20,8) slot type. Returns the bit errors corrected (0..3),
 * or -1 when the field cannot be decoded.
 */
int dmr_slot_type_get(const uint8_t *burst, uint8_t *cc, uint8_t *dt);
void dmr_slot_type_put(uint8_t *burst, uint8_t cc, uint8_t dt);

/**
 * \brief QR(16,7) EMB of voice bursts B to F. Returns the bit errors
 * corrected (0..2), or -1.
 */
int dmr_emb_get(const uint8_t *burst, uint8_t *cc, uint8_t *pi,
                uint8_t *lcss);
void dmr_emb_put(uint8_t *burst, uint8_t cc, uint8_t pi, uint8_t lcss);

/**
 * \brief BPTC(196,96) of a data burst. Returns 0 when every row and
 * column checks after correction, -1 otherwise. Two errors in the
 * parity-only rows fail a column without touching the data, so the
 * caller decides on the RS(12,9) check of the LC, not on this.
 */
int dmr_bptc_get(const uint8_t *burst, uint8_t out[12]);
void dmr_bptc_put(uint8_t *burst, const uint8_t in[12]);

/**
 * \brief Full LC (12 bytes with RS(12,9) parity XOR mask). Returns 0
 * when the parity checks.
 */
int dmr_full_lc_get(const uint8_t in[12], uint8_t mask, dmr_lc *lc);
void dmr_full_lc_put(const dmr_lc *lc, uint8_t mask, uint8_t out[12]);

/* Embedded LC, sent as four 32-bit fragments in voice bursts B to E. */
typedef struct {
    uint8_t raw[128];
    uint8_t state;     /* fragments collected */
} dmr_emb_lc;

/**
 * \brief Add the fragment of one voice burst. Returns 1 when a whole LC
 * was assembled and passed its checks, then lc holds it.
 */
int dmr_emb_lc_add(dmr_emb_lc *e, const uint8_t *burst, uint8_t lcss,
                   dmr_lc *lc);

/**
 * \brief Build the four fragments of an LC: frag[n] is 32 bits for
 * voice burst B + n, with LCSS 1, 3, 3, 2.
 */
void dmr_emb_lc_build(const dmr_lc *lc, uint8_t frag[4][32]);
void dmr_emb_frag_put(uint8_t *burst, const uint8_t *frag32);

/**
 * \brief The three 72-bit AMBE+2 frames of a voice burst, each as nine
 * bytes MSB first in air order.
 */
void dmr_voice_get(const uint8_t *burst, uint8_t ambe[3][9]);
void dmr_voice_put(uint8_t *burst, const uint8_t ambe[3][9]);

#ifdef __cplusplus
}
#endif

#endif /* DMR_H */
