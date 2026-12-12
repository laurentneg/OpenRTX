/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * C62_NXDN_DIAG: print on the console what the NXDN receiver hears in a
 * call (every layer 3 message, failed FACCH1, non-superframe SACCH,
 * UDCH), to find the format a radio uses. The receiver only queues
 * them: this thread, at the lowest priority, does the slow printing,
 * away from the audio path.
 *
 * NXDN <kind> lich=<LICH> rfct/fct/opt: <hex>
 */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include "rtx/dv_link.h"

static const char *const kinds[] = {
    "SACCH", "FACCH1", "FACCH1-BAD", "SACCH-NS", "UDCH"
};
static const uint8_t lens[] = { 9, 10, 14, 4, 14 };

static void nxdn_diag_thread(void *a, void *b, void *c)
{
    uint8_t m[DV_NXDN_DIAG_LEN];
    unsigned lost;

    (void) a;
    (void) b;
    (void) c;
    printk("NXDN diag on\n");
    for (;;) {
        while (dv_link_nxdn_diag(m, &lost)) {
            unsigned k = (m[0] < 5) ? m[0] : 0;

            if (lost != 0)
                printk("NXDN lost %u\n", lost);
            printk("NXDN %s lich=%02x %u/%u/%u type=%02x:", kinds[k], m[1],
                   m[1] >> 6, (m[1] >> 4) & 3, (m[1] >> 2) & 3,
                   m[2] & 0x3f);
            for (unsigned i = 0; i < lens[k]; i++)
                printk(" %02x", m[2 + i]);
            printk("\n");
        }
        k_msleep(100);
    }
}

K_THREAD_DEFINE(nxdn_diag, 1024, nxdn_diag_thread, NULL, NULL, NULL,
                K_LOWEST_APPLICATION_THREAD_PRIO, 0, 0);
