/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef C62_CODEPLUG_LINK_H
#define C62_CODEPLUG_LINK_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Live codeplug transfer over the programming cable (UART 115200).
 * Open Menu > Apps > PC link, then use CHIRP or scripts/c62_codeplug.py.
 * A dedicated thread owns the UART while active.
 */

#define C62_CPL_PART_SIZE 0xA0000u
/** Channels / settings / identities / scan (contacts stay beyond this). */
#define C62_CPL_CODEPLUG_SPAN 0x10000u
#define C62_CPL_PAGE          4096u
#define C62_CPL_VERSION       3u
/* OCPL offsets of the app slots (apps/openrtx_app.h) */
#define C62_CPL_APPS_BASE     0x80000000u

enum c62_cpl_status {
    C62_CPL_IDLE = 0,
    C62_CPL_WAIT,
    C62_CPL_ACTIVE,
    C62_CPL_READING,
    C62_CPL_WRITING,
    C62_CPL_ERROR,
};

void c62_codeplug_link_start(void);
void c62_codeplug_link_stop(void);
bool c62_codeplug_link_active(void);

/**
 * \brief Start the link on the host's wake burst (no key pressed): it
 * ends on Q, on C (reboot) or after 10 s without a frame.
 */
void c62_codeplug_link_wake(void);

/**
 * \brief True while a link started by the wake burst runs.
 */
bool c62_codeplug_link_woken(void);

uint32_t c62_codeplug_link_frames(void);
uint32_t c62_codeplug_link_crc_errors(void);

/** UI may call this; the link thread does the real work. */
void c62_codeplug_link_poll(void);

enum c62_cpl_status c62_codeplug_link_status(void);
uint32_t c62_codeplug_link_progress(void);

#ifdef __cplusplus
}
#endif

#endif /* C62_CODEPLUG_LINK_H */
