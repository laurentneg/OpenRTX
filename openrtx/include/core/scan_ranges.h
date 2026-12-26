/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SCAN_RANGES_H
#define SCAN_RANGES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Named frequency ranges for the VFO scan (Menu > Scan > Ranges), also
 * outside the amateur bands. A VFO scan goes from lo to hi in steps of
 * step (the VFO step when 0), then starts again from lo. "None" scans
 * the whole band the receiver covers around the VFO, in steps counted
 * from the VFO frequency.
 */

#define SCAN_RANGE_MAX       16
#define SCAN_RANGE_LABEL_LEN 10

#define SCAN_RANGES_VALID    0x01   /* table written at least once */

typedef struct
{
    char     label[SCAN_RANGE_LABEL_LEN]; /**< Not NUL terminated when full */
    uint8_t  used;                        /**< 1 when the slot is in use   */
    uint8_t  _spare;
    uint32_t lo;                          /**< Lowest frequency, Hz        */
    uint32_t hi;                          /**< Highest frequency, Hz       */
    uint32_t step;                        /**< Hz, 0 = the VFO step        */
}
__attribute__((packed)) scanRange_t;      /* 24 bytes */

typedef struct
{
    scanRange_t r[SCAN_RANGE_MAX];
    uint8_t     def;                      /**< 0 = None, else slot + 1   */
    uint8_t     flags;                    /**< SCAN_RANGES_VALID         */
    uint8_t     _spare[2];
}
__attribute__((packed)) scanRangeTable_t; /* 388 bytes */

/**
 * \brief Fill a table with the preset ranges: 2 m, 70 cm, Air, PMR446 and
 * Marine VHF; default None.
 *
 * @param t: table to fill.
 */
void scan_ranges_defaults(scanRangeTable_t *t);

/**
 * @param t: table.
 * @return number of slots in use.
 */
uint8_t scan_ranges_count(const scanRangeTable_t *t);

/**
 * @param t: table.
 * @param pos: row of the list, 0-based, among the slots in use.
 * @return the slot of that row, or SCAN_RANGE_MAX.
 */
uint8_t scan_ranges_slot_at(const scanRangeTable_t *t, uint8_t pos);

/**
 * @param t: table.
 * @param slot: slot in use.
 * @return its row in the list, or 0.
 */
uint8_t scan_ranges_row_of(const scanRangeTable_t *t, uint8_t slot);

/**
 * @param t: table.
 * @return the first free slot, or SCAN_RANGE_MAX.
 */
uint8_t scan_ranges_free_slot(const scanRangeTable_t *t);

/**
 * Next selection after sel, None included: 0 = None, slot + 1 otherwise.
 *
 * @param t: table.
 * @param sel: current selection.
 * @param up: true for the next one, false for the one before.
 * @return the selection.
 */
uint8_t scan_ranges_cycle(const scanRangeTable_t *t, uint8_t sel, bool up);

/**
 * @param r: range.
 * @return true when used, with lo < hi.
 */
bool scan_range_ok(const scanRange_t *r);

/**
 * Label as a C string.
 *
 * @param r: range.
 * @param buf: destination.
 * @param len: size of buf.
 */
void scan_range_label(const scanRange_t *r, char *buf, size_t len);

/**
 * Number of scan entries from lo to hi included, at step Hz, at most
 * 65535.
 *
 * @param lo: lowest frequency, Hz.
 * @param hi: highest frequency, Hz.
 * @param step: step, Hz.
 * @return the number of entries, 0 when the range is empty.
 */
uint16_t scan_range_entries(uint32_t lo, uint32_t hi, uint32_t step);

/** Entries of a VFO scan: entry e is lo + freq_step_span(step, e). */
struct scanVfoList {
    uint32_t lo;    /**< frequency of entry 0, Hz            */
    uint32_t step;  /**< Hz                                  */
    uint16_t total; /**< entries                             */
    uint16_t first; /**< entry to probe first                */
};

/**
 * Entries of a VFO scan. A range goes from its own low edge, whatever the
 * VFO frequency. Without one, the VFO frequency is an entry and the others
 * are whole steps away from it, as far as allowed() goes on each side:
 * the channels of PMR446 are 6.25 kHz off the multiples of 12.5 kHz. The
 * scan starts after f when f is in the list, else at its start.
 *
 * @param l: list to fill.
 * @param r: range, or NULL for None.
 * @param f: VFO frequency, Hz.
 * @param step: VFO step, Hz, not 0.
 * @param allowed: whether the receiver covers a frequency.
 * @param extended: passed on to allowed().
 */
void scan_range_list(struct scanVfoList *l, const scanRange_t *r, uint32_t f,
                     uint32_t step, bool (*allowed)(uint32_t hz, bool ext),
                     bool extended);

/** Read the table from the storage. @return 0, or -1 when absent. */
int nvm_readScanRanges(scanRangeTable_t *t);

/** Write the table to the storage. @return 0, or -1 on error. */
int nvm_writeScanRanges(const scanRangeTable_t *t);

#ifdef __cplusplus
}
#endif

#endif /* SCAN_RANGES_H */
