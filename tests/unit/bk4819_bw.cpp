/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <stddef.h>
#include <stdint.h>

extern "C" {
#include "drivers/baseband/BK4819.h"
void delayUs(unsigned int) { }
void delayMs(unsigned int) { }
}

/* A chip that only keeps its registers */
static uint16_t regs[128];
static uint8_t addr;
static bool haveAddr;
static int writes;
static uint16_t dcsLow, dcsHigh;    // REG_08 is two registers in one

static int transfer(const struct spiDevice *, const void *tx, void *rx,
                    const size_t size)
{
    const uint8_t *t = (const uint8_t *) tx;
    uint8_t *r = (uint8_t *) rx;

    if (!haveAddr) {
        addr = t[0];
        haveAddr = true;
    } else if (rx != NULL && size == 2) {
        r[0] = regs[addr & 0x7f] >> 8;
        r[1] = regs[addr & 0x7f] & 0xff;
    } else {
        regs[addr & 0x7f] = (uint16_t) ((t[0] << 8) | t[1]);
        if ((addr & 0x7f) == 0x08)
            ((t[0] & 0x80) ? dcsHigh : dcsLow) = regs[0x08] & 0xfff;
        writes++;
    }
    return 0;
}

static int gpioMode(const struct gpioDev *, const uint8_t, const uint16_t)
{
    return 0;
}
static void csHigh(const struct gpioDev *, const uint8_t) { }
static void csLow(const struct gpioDev *, const uint8_t) { haveAddr = false; }
static bool gpioRead(const struct gpioDev *, const uint8_t) { return false; }

static const struct gpioApi api = { gpioMode, csHigh, csLow, gpioRead };
static const struct gpioDev port = { &api, NULL };
static const struct spiDevice spi = { transfer, NULL, NULL };
static const struct BK4819 chip = { &spi, { &port, 0 } };

/* What the chip has after the driver's init; 43 is a made-up reset value */
static const uint16_t FM_43 = 0x3408, FM_40 = 0x34d2;

/*
 * The driver remembers that it is in 6.25 kHz, and the cases run in any
 * order: out of it first, whatever the case before left.
 */
static void startWide()
{
    bk4819_SetFilterBandwidth(&chip, 0);
    regs[0x43] = FM_43;
    regs[0x40] = FM_40;
}

TEST_CASE("6.25 kHz narrows the filter and halves the deviation", "[bk4819]")
{
    regs[0x43] = FM_43;
    regs[0x40] = 0x3000;
    bk4819_init(&chip);
    REQUIRE(regs[0x40] == FM_40);

    bk4819_SetFilterBandwidth(&chip, 2);
    REQUIRE(((regs[0x43] >> 12) & 7) == 1);         // 2.0 kHz
    REQUIRE(((regs[0x43] >> 9) & 7) == 0);          // 1.7 kHz, weak
    REQUIRE(((regs[0x43] >> 4) & 3) == 0);          // 12.5 kHz mode
    REQUIRE((regs[0x43] & 0x800b) == (FM_43 & 0x800b));
    REQUIRE((regs[0x40] & 0xf000) == (FM_40 & 0xf000));
    REQUIRE((regs[0x40] & 0x0fff) == 0x4d2 / 2);

    /* Twice, as RX then TX do, then back to each of the others */
    bk4819_SetFilterBandwidth(&chip, 2);
    bk4819_SetFilterBandwidth(&chip, 0);
    REQUIRE(regs[0x43] == FM_43);
    REQUIRE(regs[0x40] == FM_40);
    bk4819_SetFilterBandwidth(&chip, 2);
    bk4819_SetFilterBandwidth(&chip, 1);
    REQUIRE(regs[0x43] == (FM_43 | 0x20));
    REQUIRE(regs[0x40] == FM_40);
}

TEST_CASE("6.25 kHz leaves the demodulator gain alone", "[bk4819]")
{
    regs[0x43] = FM_43;
    regs[0x40] = 0x3000;
    bk4819_init(&chip);

    /* The level is made up on the samples (core/fm_narrow.h), once; the
     * deviation is halved once, however often the width is set */
    for (int i = 0; i < 4; i++)
        bk4819_SetFilterBandwidth(&chip, 2);
    REQUIRE((regs[0x40] & 0x0fff) == 0x269);
    REQUIRE((regs[0x43] & 0x0004) == (FM_43 & 0x0004));
}

TEST_CASE("12.5 and 25 kHz write what they did", "[bk4819]")
{
    startWide();
    writes = 0;
    bk4819_SetFilterBandwidth(&chip, 1);
    REQUIRE(regs[0x43] == (FM_43 | 0x20));
    bk4819_SetFilterBandwidth(&chip, 0);
    REQUIRE(regs[0x43] == FM_43);
    bk4819_SetFilterBandwidth(&chip, 3);            // not used: 25 kHz
    REQUIRE(regs[0x43] == (FM_43 | 0x20));
    REQUIRE(regs[0x40] == FM_40);
    REQUIRE(writes == 3);
}

TEST_CASE("AM between two FM channels keeps the FM registers", "[bk4819]")
{
    startWide();
    bk4819_SetFilterBandwidth(&chip, 2);
    uint16_t narrow = regs[0x43];
    bk4819_set_am(&chip, true);
    REQUIRE(regs[0x43] != narrow);
    bk4819_set_am(&chip, false);
    REQUIRE(regs[0x43] == narrow);
    bk4819_SetFilterBandwidth(&chip, 0);
    REQUIRE(regs[0x43] == FM_43);
    REQUIRE(regs[0x40] == FM_40);
}

TEST_CASE("CTCSS and DCS words", "[bk4819]")
{
    regs[0x51] = 0x0033;                    // A made-up reset value
    bk4819_init(&chip);

    bk4819_enable_tx_ctcss(&chip, 885);
    REQUIRE(regs[0x07] == 1827);
    REQUIRE(regs[0x51] == 0x9033);
    bk4819_enable_rx_ctcss(&chip, 2541);    // Used to overflow
    REQUIRE(regs[0x07] == 5246);
    REQUIRE(regs[0x51] == 0x1033);

    bk4819_enable_cdcss(&chip, 0x763813);
    REQUIRE(regs[0x07] == (0x4000 | 0x0ad7));
    REQUIRE(regs[0x51] == 0x8033);
    REQUIRE(dcsLow == 0x813);
    REQUIRE(dcsHigh == 0x763);

    regs[0x0c] = 1 << 10;                   // CTCSS found is not DCS found
    REQUIRE_FALSE(bk4819_get_cdcss(&chip));
    regs[0x0c] = 1 << 14;
    REQUIRE(bk4819_get_cdcss(&chip));
    REQUIRE(bk4819_get_ctcss(&chip) == 0);

    bk4819_disable_ctdcss(&chip);
    REQUIRE((regs[0x51] & 0x8000) == 0);
    bk4819_enable_tx_ctcss(&chip, 885);     // Nothing left of the DCS
    REQUIRE(regs[0x51] == 0x9033);
}
