/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * C62_NXDN_DIAG: print on the console the NXDN messages heard that are
 * not a VCALL (talker alias, unknown types), to find the format a radio
 * uses. The receiver only queues them: this thread, at the lowest
 * priority, does the slow printing, away from the audio path.
 */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include "rtx/dv_link.h"

static void nxdn_diag_thread(void *a, void *b, void *c)
{
    uint8_t m[11];

    (void) a;
    (void) b;
    (void) c;
    for (;;) {
        while (dv_link_nxdn_diag(m)) {
            printk("NXDN %s type %02x:", m[0] ? "FACCH1" : "SACCH",
                   m[1] & 0x3f);
            for (int i = 1; i < 11; i++)
                printk(" %02x", m[i]);
            printk("\n");
        }
        k_msleep(200);
    }
}

K_THREAD_DEFINE(nxdn_diag, 1024, nxdn_diag_thread, NULL, NULL, NULL,
                K_LOWEST_APPLICATION_THREAD_PRIO, 0, 0);
