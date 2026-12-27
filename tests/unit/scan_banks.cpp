/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstring>

extern "C" {
#include "core/scan_banks.h"
#include "../../platform/drivers/NVM/scan_area_c62.h"
}

static void make(scanBankTable_t *t, uint8_t slot, const char *label)
{
    std::memset(&t->b[slot], 0, sizeof(t->b[slot]));
    std::memcpy(t->b[slot].label, label, std::strlen(label));
    t->b[slot].used = 1;
}

TEST_CASE("Scan banks: layout and slots", "[scan][banks]")
{
    scanBankTable_t t;

    /* In RAM: 512 channels. The C62 stores the first 128 as before. */
    REQUIRE(sizeof(scanBank_t) == 76);
    REQUIRE(sizeof(scanBankTable_t) == 2500);
    std::memset(&t, 0, sizeof(t));
    REQUIRE(scan_banks_count(&t) == 0);
    REQUIRE(scan_banks_free_slot(&t) == 0);
    make(&t, 0, "Relais");
    make(&t, 2, "Simplex");
    REQUIRE(scan_banks_count(&t) == 2);
    REQUIRE(scan_banks_slot_at(&t, 1) == 2);
    REQUIRE(scan_banks_slot_at(&t, 2) == SCAN_BANK_MAX);
    REQUIRE(scan_banks_row_of(&t, 2) == 1);
    REQUIRE(scan_banks_free_slot(&t) == 1);
}

TEST_CASE("Scan banks: 32 banks", "[scan][banks]")
{
    scanBankTable_t t;

    REQUIRE(SCAN_BANK_MAX == 32);
    std::memset(&t, 0, sizeof(t));
    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
        make(&t, i, "Bank");
    REQUIRE(scan_banks_count(&t) == 32);
    REQUIRE(scan_banks_free_slot(&t) == SCAN_BANK_MAX);
    scan_banks_set_of(&t, 12, 0x80010001u);
    REQUIRE(scan_bank_has(&t.b[31], 12));
    REQUIRE(scan_bank_has(&t.b[16], 12));
    REQUIRE_FALSE(scan_bank_has(&t.b[15], 12));
    REQUIRE(scan_banks_of(&t, 12) == 0x80010001u);
}

TEST_CASE("Scan banks: the area on the flash", "[scan][banks]")
{
    static slArea_t a;
    scanBankTable_t t;
    scanBankTable_t back;

    /* The first ten banks where they always were. */
    REQUIRE(offsetof(slArea_t, banks) == 388);
    REQUIRE(offsetof(slArea_t, more) == 688);
    REQUIRE(offsetof(slArea_t, more2) == 1216);
    REQUIRE(sizeof(slArea_t) == 2888);

    std::memset(&a, 0, sizeof(a));
    std::memset(&t, 0, sizeof(t));
    t.flags = SCAN_BANKS_VALID;
    make(&t, 0, "Relais");
    make(&t, 9, "Dix");
    scan_bank_set(&t.b[9], 3, true);
    scan_bank_set(&t.b[9], 500, true);
    scan_bank_set_roam(&t.b[9], 1);
    scan_set_skip(&t, 511, true);
    sl_banks_to_flash(&t, &a);
    /* Up to ten banks: the length an older firmware takes. */
    REQUIRE(sl_length(&a) == 1216);
    sl_banks_to_ram(&a, &back);
    REQUIRE(std::memcmp(&t, &back, sizeof(t)) == 0);

    make(&t, 10, "Onze");
    make(&t, 31, "Dernier");
    scan_bank_set(&t.b[31], 1, true);
    scan_bank_set(&t.b[31], 499, true);
    scan_bank_set_weak(&t.b[31], 2);
    sl_banks_to_flash(&t, &a);
    REQUIRE(sl_length(&a) == 2888);
    sl_banks_to_ram(&a, &back);
    REQUIRE(std::memcmp(&t, &back, sizeof(t)) == 0);
}

TEST_CASE("Scan banks: a channel in several banks", "[scan][banks]")
{
    scanBankTable_t t;
    char buf[16];

    std::memset(&t, 0, sizeof(t));
    make(&t, 0, "Relais");
    make(&t, 1, "Locaux");
    scan_bank_set(&t.b[0], 5, true);
    scan_bank_set(&t.b[0], 63, true);
    scan_bank_set(&t.b[1], 5, true);
    REQUIRE(scan_bank_has(&t.b[0], 5));
    REQUIRE(scan_bank_has(&t.b[1], 5));
    REQUIRE_FALSE(scan_bank_has(&t.b[1], 63));
    REQUIRE(scan_bank_size(&t.b[0]) == 2);
    REQUIRE(scan_banks_of(&t, 5) == 0x3);

    /* From the channel editor: only in "Locaux" now. */
    scan_banks_set_of(&t, 5, 0x2);
    REQUIRE_FALSE(scan_bank_has(&t.b[0], 5));
    REQUIRE(scan_bank_has(&t.b[1], 5));

    /* Out of range channels are ignored. */
    scan_bank_set(&t.b[0], SCAN_BANK_CHANNELS, true);
    REQUIRE(scan_bank_size(&t.b[0]) == 1);

    /* Channels past 128 and up to 512. */
    REQUIRE(SCAN_BANK_CHANNELS == 512);
    scan_bank_set(&t.b[0], 300, true);
    scan_bank_set(&t.b[0], 511, true);
    REQUIRE(scan_bank_has(&t.b[0], 511));
    REQUIRE(scan_bank_size(&t.b[0]) == 3);
    REQUIRE(scan_banks_of(&t, 300) == 0x1);
    scan_set_skip(&t, 400, true);
    REQUIRE(scan_skip(&t, 400));
    scan_bank_set(&t.b[0], 300, false);
    scan_bank_set(&t.b[0], 511, false);
    scan_set_skip(&t, 400, false);

    scan_bank_label(&t.b[1], buf, sizeof(buf));
    REQUIRE(std::strcmp(buf, "Locaux") == 0);
}

TEST_CASE("Scan banks: skip and delete", "[scan][banks]")
{
    scanBankTable_t t;

    std::memset(&t, 0, sizeof(t));
    make(&t, 0, "Relais");
    scan_bank_set(&t.b[0], 7, true);
    scan_set_skip(&t, 7, true);
    REQUIRE(scan_skip(&t, 7));
    REQUIRE_FALSE(scan_skip(&t, 8));

    scan_banks_forget(&t, 7);
    REQUIRE_FALSE(scan_skip(&t, 7));
    REQUIRE_FALSE(scan_bank_has(&t.b[0], 7));

    /* A deleted bank holds no channel. */
    scan_bank_set(&t.b[0], 9, true);
    t.b[0].used = 0;
    REQUIRE_FALSE(scan_bank_has(&t.b[0], 9));
    REQUIRE(scan_banks_of(&t, 9) == 0);
}
