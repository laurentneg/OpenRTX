/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/close_call.h"
#include "core/spectrum.h"
#include "interfaces/delays.h"
#include "interfaces/radio.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

/* Bands swept. The counter listens through the same front ends. */
static const struct
{
    freq_t lo;
    freq_t hi;
}
bands[2] = { { 136000000, 174000000 }, { 400000000, 480000000 } };

#define NO_FREQ 0

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* Under the lock */
static bool     active;
static bool     searching;
static ccBand_t band_sel;
static ccList_t list;
static ccHit_t  skip[CC_SKIP_MAX];
static uint8_t  skip_n;             /* passed over so far, all of them */
static freq_t   heard;
static freq_t   wanted;             /* capture the user chose */
static bool     recheck;            /* measure the captures left again */
static bool     fresh;              /* new search: phases from the start */
static long long collect_end;       /* 0 until something was captured */
static freq_t   shown_at;
static bool     shown_counting;
static uint32_t epoch;              /* changes with every order */

/* Of the RTX thread alone */
static bool     counter_on;
static bool     no_counter;
static long long count_end;
static uint8_t  band;               /* 0 VHF, 1 UHF */
static bool     count_done;
static uint16_t chunk;
static freq_t   sweep_at[2];
static int16_t  floor_dbm[2];
static int16_t  levels[CC_SWEEP_CHUNK];

/* Radios without a frequency counter: the sweep does it all. */
__attribute__((weak)) bool radio_freqCounterStart(bool uhf)
{
    (void)uhf;
    return false;
}

__attribute__((weak)) bool radio_freqCounterRead(freq_t *freq)
{
    (void)freq;
    return false;
}

__attribute__((weak)) void radio_freqCounterStop(void)
{
}

static uint32_t apart(freq_t a, freq_t b)
{
    return (a > b) ? a - b : b - a;
}

static void drop_at(ccList_t *l, uint8_t i)
{
    l->n--;
    memmove(&l->hit[i], &l->hit[i + 1], (size_t)(l->n - i) * sizeof(ccHit_t));
}

bool cc_list_add(ccList_t *l, freq_t freq, int16_t dbm)
{
    uint8_t at;

    for (uint8_t i = 0; i < l->n; i++)
    {
        uint32_t d = apart(l->hit[i].freq, freq);

        /* The same frequency has a new level; a neighbour must be stronger */
        if (d != 0 && d <= CC_SAME_HZ && l->hit[i].dbm >= dbm)
            return false;
        if (d > CC_SAME_HZ && d <= CC_SPLATTER_HZ &&
            l->hit[i].dbm >= dbm + CC_SPLATTER_DB)
            return false;
    }
    for (int i = l->n - 1; i >= 0; i--)
    {
        uint32_t d = apart(l->hit[i].freq, freq);

        if (d <= CC_SAME_HZ ||
            (d <= CC_SPLATTER_HZ && dbm >= l->hit[i].dbm + CC_SPLATTER_DB))
            drop_at(l, (uint8_t)i);
    }

    for (at = 0; at < l->n && l->hit[at].dbm >= dbm; at++)
        ;
    if (at >= CC_HITS_MAX)
        return false;
    if (l->n == CC_HITS_MAX)
        l->n--;
    memmove(&l->hit[at + 1], &l->hit[at],
            (size_t)(l->n - at) * sizeof(ccHit_t));
    l->hit[at].freq = freq;
    l->hit[at].dbm = dbm;
    l->n++;
    return true;
}

int cc_list_find(const ccList_t *l, freq_t freq)
{
    for (uint8_t i = 0; i < l->n; i++)
    {
        if (l->hit[i].freq == freq)
            return i;
    }
    return -1;
}

void cc_list_remove(ccList_t *l, freq_t freq)
{
    int i = cc_list_find(l, freq);

    if (i >= 0)
        drop_at(l, (uint8_t)i);
}

static freq_t nearest(freq_t freq, freq_t step)
{
    return (freq + step / 2) / step * step;
}

freq_t cc_snap(freq_t freq)
{
    freq_t a = nearest(freq, 12500);
    freq_t b = nearest(freq, 6250);
    freq_t c = nearest(freq, 5000);

    /* The frequencies in use are mostly there, and a count is not exact */
    if (apart(a, freq) <= 1200)
        return a;
    return (apart(b, freq) <= apart(c, freq)) ? b : c;
}

/* Under the lock: back to searching, whatever was going on. */
static void search_again(void)
{
    heard = NO_FREQ;
    wanted = NO_FREQ;
    collect_end = 0;
    searching = true;
    epoch++;
}

static void start_over(ccBand_t b)
{
    memset(&list, 0, sizeof(list));
    memset(skip, 0, sizeof(skip));
    skip_n = 0;
    band_sel = b;
    recheck = false;
    fresh = true;
    shown_at = bands[(b == CC_BAND_UHF) ? 1 : 0].lo;
    shown_counting = false;
    search_again();
}

void close_call_start(ccBand_t b)
{
    freq_t f;

    if (b >= CC_BAND_COUNT)
        b = CC_BAND_ALL;
    pthread_mutex_lock(&lock);
    start_over(b);
    active = true;
    f = shown_at;
    pthread_mutex_unlock(&lock);
    spectrum_start_list(&f, 1);
}

void close_call_stop(void)
{
    pthread_mutex_lock(&lock);
    active = false;
    searching = false;
    epoch++;
    pthread_mutex_unlock(&lock);
    spectrum_stop();
}

bool close_call_is_active(void)
{
    bool on;

    pthread_mutex_lock(&lock);
    on = active;
    pthread_mutex_unlock(&lock);
    return on;
}

bool close_call_is_searching(void)
{
    bool on;

    pthread_mutex_lock(&lock);
    on = active && searching;
    pthread_mutex_unlock(&lock);
    return on;
}

void close_call_next(void)
{
    pthread_mutex_lock(&lock);
    if (active && heard != NO_FREQ)
    {
        int at = cc_list_find(&list, heard);
        ccHit_t *s = &skip[skip_n % CC_SKIP_MAX];

        s->freq = heard;
        s->dbm = (at >= 0) ? list.hit[at].dbm : CC_FLOOR_DEFAULT_DBM;
        skip_n++;
        /* Past the end, the oldest ones are replaced */
        if (skip_n == 2 * CC_SKIP_MAX)
            skip_n = CC_SKIP_MAX;
        cc_list_remove(&list, heard);
        search_again();
        recheck = true;
        pthread_mutex_unlock(&lock);
        spectrum_set_hold(false);
        return;
    }
    pthread_mutex_unlock(&lock);
}

void close_call_listen(freq_t freq)
{
    pthread_mutex_lock(&lock);
    if (active && freq != NO_FREQ && freq != heard)
    {
        /*
         * Through the search, even from one capture to the next: the
         * receiver leaves Auto, which forgets what it heard.
         */
        search_again();
        wanted = freq;
        pthread_mutex_unlock(&lock);
        spectrum_set_hold(false);
        return;
    }
    pthread_mutex_unlock(&lock);
}

void close_call_set_band(ccBand_t b)
{
    if (b >= CC_BAND_COUNT)
        b = CC_BAND_ALL;
    pthread_mutex_lock(&lock);
    if (!active)
    {
        pthread_mutex_unlock(&lock);
        return;
    }
    start_over(b);
    pthread_mutex_unlock(&lock);
    spectrum_set_hold(false);
}

void close_call_view(ccView_t *v)
{
    int16_t live = SPECTRUM_FLOOR_DBM;

    if (spectrum_is_hold())
        spectrum_copy(&live, NULL, 1);
    pthread_mutex_lock(&lock);
    v->list = list;
    v->heard = heard;
    v->heard_dbm = live;
    v->at = shown_at;
    v->counting = shown_counting;
    v->band = band_sel;
    pthread_mutex_unlock(&lock);
}

/* Under the lock: passed over by the user, or the splatter of one. */
static bool passed_over(freq_t freq, int16_t dbm)
{
    uint8_t n = (skip_n < CC_SKIP_MAX) ? skip_n : CC_SKIP_MAX;

    for (uint8_t i = 0; i < n; i++)
    {
        uint32_t d = apart(skip[i].freq, freq);

        if (d <= CC_SAME_HZ ||
            (d <= CC_SPLATTER_HZ && dbm <= skip[i].dbm - CC_SPLATTER_DB))
            return true;
    }
    return false;
}

static int16_t level_on(rtxStatus_t *st, freq_t freq)
{
    st->rxFrequency = freq;
    return (int16_t)spectrum_probe(st);
}

static int16_t threshold(uint8_t b)
{
    return (int16_t)(floor_dbm[b] + CC_MARGIN_DB);
}

/* Keep a signal measured on freq, unless the orders changed meanwhile. */
static void capture(uint32_t seen, freq_t freq, int16_t dbm)
{
    pthread_mutex_lock(&lock);
    if (active && searching && seen == epoch && !passed_over(freq, dbm) &&
        cc_list_add(&list, freq, dbm) && collect_end == 0)
        collect_end = getTick() + CC_COLLECT_MS;
    pthread_mutex_unlock(&lock);
}

static uint8_t band_of(freq_t freq)
{
    return (freq >= bands[1].lo) ? 1 : 0;
}

static bool in_band(uint8_t b, freq_t freq)
{
    return freq >= bands[b].lo && freq <= bands[b].hi;
}

/*
 * Centre of a signal the sweep met near freq. The 25 kHz filter reads the
 * same level on several steps: take the middle of the strong ones.
 */
static void refine(rtxStatus_t *st, uint32_t seen, freq_t freq)
{
    enum { SIDE = 5, STEP = 6250 };
    int16_t v[2 * SIDE + 1];
    int best = 0;
    int lo;
    int hi;
    freq_t f;
    int16_t dbm;

    for (int i = 0; i <= 2 * SIDE; i++)
    {
        v[i] = level_on(st, (freq_t)((int64_t)freq + (i - SIDE) * STEP));
        if (v[i] > v[best])
            best = i;
    }
    for (lo = best; lo > 0 && v[lo - 1] >= v[best] - 6; lo--)
        ;
    for (hi = best; hi < 2 * SIDE && v[hi + 1] >= v[best] - 6; hi++)
        ;
    f = cc_snap((freq_t)((int64_t)freq + (lo + hi - 2 * SIDE) * STEP / 2));
    if (!in_band(band_of(f), f))
        return;
    dbm = level_on(st, f);
    if (dbm >= threshold(band_of(f)))
        capture(seen, f, dbm);
}

static int by_level(const void *a, const void *b)
{
    return *(const int16_t *)a - *(const int16_t *)b;
}

/* The next band to search, after the current one has had its turn. */
static void next_band(ccBand_t sel)
{
    count_done = false;
    chunk = 0;
    if (sel == CC_BAND_ALL)
        band ^= 1;
    else
        band = (sel == CC_BAND_UHF) ? 1 : 0;
}

/* One slice of the counter. Returns true when its turn is over. */
static bool count_slice(rtxStatus_t *st, uint32_t seen)
{
    freq_t f = NO_FREQ;

    if (no_counter)
        return true;
    if (!counter_on)
    {
        /* The receiver runs, on this band */
        level_on(st, bands[band].lo);
        if (!radio_freqCounterStart(band == 1))
        {
            no_counter = true;
            return true;
        }
        counter_on = true;
        count_end = getTick() + CC_COUNT_TIMEOUT_MS;
        return false;
    }
    if (!radio_freqCounterRead(&f))
    {
        if (getTick() < count_end)
        {
            delayMs(5);
            return false;
        }
        f = NO_FREQ;
    }
    close_call_release();
    f = cc_snap(f);
    /* Without a strong signal the counter answers anything */
    if (in_band(band, f))
    {
        int16_t dbm = level_on(st, f);

        if (dbm >= threshold(band))
            capture(seen, f, dbm);
    }
    return true;
}

/* One slice of the sweep. Returns true when its turn is over. */
static bool sweep_slice(rtxStatus_t *st, uint32_t seen)
{
    for (uint8_t i = 0; i < CC_SWEEP_HOPS && chunk < CC_SWEEP_CHUNK; i++)
    {
        freq_t f = sweep_at[band];
        int16_t dbm = level_on(st, f);
        bool known = false;

        levels[chunk++] = dbm;
        f += CC_SWEEP_STEP;
        sweep_at[band] = (f > bands[band].hi) ? bands[band].lo : f;
        f -= CC_SWEEP_STEP;
        if (dbm < threshold(band))
            continue;

        /* Met before, by the counter or a step ago */
        pthread_mutex_lock(&lock);
        known = passed_over(f, dbm);
        for (uint8_t k = 0; k < list.n; k++)
            known |= apart(list.hit[k].freq, f) <= CC_SWEEP_STEP;
        pthread_mutex_unlock(&lock);
        if (!known)
        {
            refine(st, seen, f);
            return chunk >= CC_SWEEP_CHUNK;
        }
    }
    return chunk >= CC_SWEEP_CHUNK;
}

/* The captures left after one was passed over: are they still there? */
static void measure_again(rtxStatus_t *st, uint32_t seen)
{
    ccList_t old;

    pthread_mutex_lock(&lock);
    old = list;
    if (seen == epoch)
        memset(&list, 0, sizeof(list));
    pthread_mutex_unlock(&lock);
    for (uint8_t i = 0; i < old.n; i++)
    {
        int16_t dbm = level_on(st, old.hit[i].freq);

        if (dbm >= threshold(band_of(old.hit[i].freq)))
            capture(seen, old.hit[i].freq, dbm);
    }
}

/* Listen to the wanted capture, or the strongest once the others had
 * their chance. Returns true when the search is over. */
static bool settle(void)
{
    freq_t f = NO_FREQ;

    pthread_mutex_lock(&lock);
    if (active && searching)
    {
        if (wanted != NO_FREQ)
            f = wanted;
        else if (collect_end != 0 && getTick() >= collect_end && list.n > 0)
            f = list.hit[0].freq;
        if (f != NO_FREQ)
        {
            /*
             * The spectrum is told under the lock: an order of the user
             * comes whole before or whole after.
             */
            heard = f;
            wanted = NO_FREQ;
            searching = false;
            shown_counting = false;
            spectrum_start_list(&f, 1);
#ifdef CONFIG_DVAUTO
            spectrum_set_listen_mode(OPMODE_AUTO);
#else
            spectrum_set_listen_mode(OPMODE_FM);
#endif
            spectrum_set_hold(true);
        }
    }
    pthread_mutex_unlock(&lock);
    return f != NO_FREQ;
}

void close_call_release(void)
{
    if (!counter_on)
        return;
    radio_freqCounterStop();
    counter_on = false;
    /* The front end was moved: the next step tunes in full */
    spectrum_rx_restarted(false);
}

void close_call_hop(rtxStatus_t *st)
{
    uint32_t seen;
    ccBand_t sel;
    bool again;
    bool restart;
    bool over;

    pthread_mutex_lock(&lock);
    seen = epoch;
    sel = band_sel;
    again = recheck;
    restart = fresh;
    recheck = false;
    fresh = false;
    pthread_mutex_unlock(&lock);

    if (restart)
    {
        close_call_release();
        no_counter = false;
        count_done = false;
        chunk = 0;
        band = (sel == CC_BAND_UHF) ? 1 : 0;
        for (uint8_t b = 0; b < 2; b++)
        {
            sweep_at[b] = bands[b].lo;
            floor_dbm[b] = CC_FLOOR_DEFAULT_DBM;
        }
    }
    if (settle())
    {
        close_call_release();
        return;
    }

    /* The widest filter, for the steps of the sweep */
    st->bandwidth = BW_25;
    if (again)
    {
        close_call_release();
        measure_again(st, seen);
    }

    if (!count_done)
    {
        count_done = count_slice(st, seen);
        over = false;
    }
    else
        over = sweep_slice(st, seen);

    pthread_mutex_lock(&lock);
    if (seen == epoch)
    {
        shown_at = sweep_at[band];
        shown_counting = counter_on;
    }
    pthread_mutex_unlock(&lock);

    if (over)
    {
        qsort(levels, CC_SWEEP_CHUNK, sizeof(levels[0]), by_level);
        floor_dbm[band] = levels[CC_SWEEP_CHUNK / 2];
        next_band(sel);
    }
}
