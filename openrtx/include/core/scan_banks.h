/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SCAN_BANKS_H
#define SCAN_BANKS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Banks of memory channels made on the radio (Menu > Banks), and the
 * channels the memory scan and the memory spectrum leave out ("Skip
 * scan"). A channel may be in several banks. Channels are counted from
 * 0 (channel 1 is 0), up to SCAN_BANK_CHANNELS.
 */

#define SCAN_BANK_MAX       32     /* a mask of banks is 32 bits */
#define SCAN_BANK_LABEL_LEN 10
#define SCAN_BANK_CHANNELS  512

#define SCAN_BANKS_VALID    0x01   /* table written at least once */

/*
 * Roaming bank (a trunked network on several frequencies): the byte
 * after "used", zero in the banks made before it, which keeps them as
 * they were. Low nibble: the check of the other channels, 0 = no
 * roaming, 1 = every 30 s, 2 = 15 s, 3 = 60 s, 4 = 2 min. High nibble:
 * the weak signal that starts a check at once, 0 = -110 dBm, 1 = -105,
 * 2 = -100, 3 = -115, 4 = -120. Other values read as the default.
 */
#define SCAN_BANK_ROAM_MASK   0x0F
#define SCAN_BANK_WEAK_SHIFT  4
#define SCAN_BANK_ROAM_CODES  5
#define SCAN_BANK_WEAK_CODES  5

typedef struct
{
    char    label[SCAN_BANK_LABEL_LEN];    /**< Not NUL terminated when full */
    uint8_t used;                          /**< 1 when the slot is in use   */
    uint8_t flags;                         /**< Roaming, SCAN_BANK_ROAM_*   */
    uint8_t ch[SCAN_BANK_CHANNELS / 8];    /**< Bit n: channel n is in it   */
}
__attribute__((packed)) scanBank_t;        /* 76 bytes */

typedef struct
{
    scanBank_t b[SCAN_BANK_MAX];
    uint8_t    skip[SCAN_BANK_CHANNELS / 8];  /**< Bit n: skip channel n */
    uint8_t    flags;                         /**< SCAN_BANKS_VALID      */
    uint8_t    _spare[3];
}
__attribute__((packed)) scanBankTable_t;      /* 2500 bytes */

/** @return number of banks in use. */
uint8_t scan_banks_count(const scanBankTable_t *t);

/** @return the slot of the pos-th bank in use, or SCAN_BANK_MAX. */
uint8_t scan_banks_slot_at(const scanBankTable_t *t, uint8_t pos);

/** @return the row in the list of a slot in use. */
uint8_t scan_banks_row_of(const scanBankTable_t *t, uint8_t slot);

/** @return the first free slot, or SCAN_BANK_MAX. */
uint8_t scan_banks_free_slot(const scanBankTable_t *t);

/** @return true when channel ch is in bank b. */
bool scan_bank_has(const scanBank_t *b, uint16_t ch);

/** Put channel ch in bank b, or take it out. */
void scan_bank_set(scanBank_t *b, uint16_t ch, bool in);

/** @return number of channels of bank b. */
uint16_t scan_bank_size(const scanBank_t *b);

/** @return the banks channel ch is in, bit n for slot n. */
uint32_t scan_banks_of(const scanBankTable_t *t, uint16_t ch);

/** Put channel ch in exactly the banks of mask (bit n: slot n). */
void scan_banks_set_of(scanBankTable_t *t, uint16_t ch, uint32_t mask);

/** @return true when the scans leave channel ch out. */
bool scan_skip(const scanBankTable_t *t, uint16_t ch);

void scan_set_skip(scanBankTable_t *t, uint16_t ch, bool skip);

/** A channel deleted: out of every bank, no longer skipped. */
void scan_banks_forget(scanBankTable_t *t, uint16_t ch);

/** @return the check interval code of bank b, 0 when not roaming. */
uint8_t scan_bank_roam(const scanBank_t *b);

/** Set the check interval code (0: no roaming). */
void scan_bank_set_roam(scanBank_t *b, uint8_t code);

/** @return the check interval of a code, in ms, 0 for no roaming. */
uint32_t scan_bank_roam_ms(uint8_t code);

/** @return the next interval code, in the order Off 15 s 30 s 60 s 2 min. */
uint8_t scan_bank_roam_next(uint8_t code, int dir);

/** @return the weak signal code of bank b. */
uint8_t scan_bank_weak(const scanBank_t *b);

void scan_bank_set_weak(scanBank_t *b, uint8_t code);

/** @return the weak signal level of a code, in dBm. */
int16_t scan_bank_weak_dbm(uint8_t code);

/** @return the next weak code, from -120 to -100 dBm. */
uint8_t scan_bank_weak_next(uint8_t code, int dir);

/**
 * The roaming bank channel ch follows. With a bank selected, that bank
 * when it roams and holds ch; with all the channels, the first roaming
 * bank that holds ch.
 *
 * @param sel_slot: slot of the selected bank, SCAN_BANK_MAX for none.
 * @return the slot, or SCAN_BANK_MAX when ch does not roam.
 */
uint8_t scan_banks_roam_slot(const scanBankTable_t *t, uint16_t ch,
                             uint8_t sel_slot);

/** Label as a C string. */
void scan_bank_label(const scanBank_t *b, char *buf, size_t len);

/** Read the table from the storage. @return 0, or -1 when absent. */
int nvm_readScanBanks(scanBankTable_t *t);

/** Write the table to the storage. @return 0, or -1 on error. */
int nvm_writeScanBanks(const scanBankTable_t *t);

#ifdef __cplusplus
}
#endif

#endif /* SCAN_BANKS_H */
