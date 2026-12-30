/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CLOSE_CALL_H
#define CLOSE_CALL_H

#include "core/datatypes.h"
#include "rtx/rtx.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Close call: find a near, strong transmitter without knowing its
 * frequency, then listen to it in Auto.
 *
 * Two searches take turns on each band. The frequency counter of the
 * radio chip, where there is one, answers in a fraction of a second but
 * only for the strongest signal around. A sweep of the RSSI by steps of
 * CC_SWEEP_STEP finds the others, more slowly. Whatever says so, a signal
 * is a capture only once its level was measured on its frequency.
 *
 * The receiver is borrowed through the spectrum (core/spectrum.h), as the
 * scan does: transmission stays off and the channel comes back whole.
 */

/** Captures kept, the strongest first. */
#define CC_HITS_MAX 8
/** Frequencies the user passed over, not captured again. */
#define CC_SKIP_MAX 16

/** Never more than 10 kHz from a signal, within the 25 kHz filter. */
#define CC_SWEEP_STEP 20000
/** Sweep steps on a band before the counter has its turn again. */
#define CC_SWEEP_CHUNK 128
/** Steps per call of the RTX thread, about 30 ms. */
#define CC_SWEEP_HOPS 8

/** A capture stands this much over the noise of its band. */
#define CC_MARGIN_DB 20
/** Noise supposed until the band was swept. */
#define CC_FLOOR_DEFAULT_DBM (-115)

/** The chip counts for 200 ms; without an answer by then, go on. */
#define CC_COUNT_TIMEOUT_MS 450
/** After a first capture, time left to stronger ones. */
#define CC_COLLECT_MS 1200

/** Captures closer than this are the same signal. */
#define CC_SAME_HZ 15000
/** Nearer than this to one much stronger: its splatter. */
#define CC_SPLATTER_HZ 100000
#define CC_SPLATTER_DB 30

typedef enum
{
    CC_BAND_ALL = 0,
    CC_BAND_VHF,
    CC_BAND_UHF,
    CC_BAND_COUNT
}
ccBand_t;

typedef struct
{
    freq_t  freq;       /**< Hz */
    int16_t dbm;        /**< level measured on freq */
}
ccHit_t;

/** Captures, the strongest first. */
typedef struct
{
    ccHit_t hit[CC_HITS_MAX];
    uint8_t n;
}
ccList_t;

/** What the screen shows. */
typedef struct
{
    ccList_t list;
    freq_t   heard;     /**< frequency listened to, 0 while searching */
    int16_t  heard_dbm; /**< its level now */
    freq_t   at;        /**< frequency being swept */
    bool     counting;  /**< the frequency counter has its turn */
    ccBand_t band;
}
ccView_t;

/**
 * Put a capture in its place. The same signal is updated, the splatter of
 * a stronger one is left out, the weakest goes when the list is full.
 *
 * @return true when the capture is in the list.
 */
bool cc_list_add(ccList_t *l, freq_t freq, int16_t dbm);

/** Take the capture of a frequency out, if it is there. */
void cc_list_remove(ccList_t *l, freq_t freq);

/** @return the place of a frequency in the list, -1 when not there. */
int cc_list_find(const ccList_t *l, freq_t freq);

/**
 * Nearest usual channel of a measured frequency: on 12.5 kHz when close
 * enough, else on 5 or 6.25 kHz.
 */
freq_t cc_snap(freq_t freq);

/** Start searching. Called from the UI thread, as those below. */
void close_call_start(ccBand_t band);

/** Stop. The caller then asks for a sync of the RTX configuration. */
void close_call_stop(void);

/** @return true from close_call_start() to close_call_stop(). */
bool close_call_is_active(void);

/**
 * Pass over the capture listened to and look for another one. It is not
 * captured again before the next start.
 */
void close_call_next(void);

/** Listen to a capture of the list. */
void close_call_listen(freq_t freq);

/** Search other bands, from scratch. */
void close_call_set_band(ccBand_t band);

/** Copy what the screen shows. */
void close_call_view(ccView_t *v);

/** @return true while the RTX thread must call close_call_hop(). */
bool close_call_is_searching(void);

/**
 * One slice of the search. Called only from the RTX thread, in place of
 * spectrum_hop().
 *
 * @param st: RTX status whose rxFrequency is written for the driver.
 */
void close_call_hop(rtxStatus_t *st);

/**
 * Give the frequency counter up if it runs: the receiver is about to be
 * used for something else. Called only from the RTX thread.
 */
void close_call_release(void);

#ifdef __cplusplus
}
#endif

#endif /* CLOSE_CALL_H */
