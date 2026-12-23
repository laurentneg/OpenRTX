/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef THREADS_H
#define THREADS_H

#include <stddef.h>

/**
 * Threads' stack sizes.
 * The C62 UI stack is 8 KB. Less than that overflows while the first
 * screen is drawn, and the radio stays on the splash. The C62 simulator
 * checks this same budget and aborts when a thread exceeds it.
 */
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
#define UI_THREAD_STKSIZE     8192
#else
#define UI_THREAD_STKSIZE     2048
#endif
#if (defined(PLATFORM_C62) || defined(EMULATOR_C62)) && \
    (defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR))
/*
 * The vocoder analysis keeps an 18 KB frame on this thread. The
 * stack itself is placed in PSRAM by create_threads().
 */
#define RTX_THREAD_STKSIZE    (40 * 1024)
#elif (defined(PLATFORM_C62) || defined(EMULATOR_C62)) && defined(CONFIG_TETRA)
/*
 * The TETRA mode decodes in the rtx thread: libtetra needs up to about 1.5
 * KB (Viterbi, MAC, SDS), plus the event callback and newlib's snprintf.
 */
#define RTX_THREAD_STKSIZE    4096
#elif defined(PLATFORM_C62) || defined(EMULATOR_C62)
#define RTX_THREAD_STKSIZE    1024
#else
#define RTX_THREAD_STKSIZE    1024
#endif
#define CODEC2_THREAD_STKSIZE 16384
#define AUDIO_THREAD_STKSIZE  512

/**
 * Thread priority levels, UNIX-like: lower level, higher thread priority
 */
#ifdef _MIOSIX
#define THREAD_PRIO_RT      0
#define THREAD_PRIO_HIGH    1
#define THREAD_PRIO_NORMAL  2
#define THREAD_PRIO_LOW     3
#endif

/**
 * Spawn all the threads for the various functionalities.
 */
void create_threads();

#endif /* THREADS_H */
