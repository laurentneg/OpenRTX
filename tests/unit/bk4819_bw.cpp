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

/* Received audio for a deviation word, 12.5 kHz mode: word x (1 or 2) */
static unsigned rxLevel(uint16_t word)
{
    return (word & 0x0fffu) * ((regs[0x43] & 0x0004) ? 2u : 1u);
}

TEST_CASE("6.25 kHz is heard as loud as the other bandwidths", "[bk4819]")
{
    regs[0x43] = FM_43;
    regs[0x40] = 0x3000;
    bk4819_init(&chip);
    unsigned other = rxLevel(regs[0x40]);

    /* The deviation is halved once, however often the width is set */
    for (int i = 0; i < 4; i++)
        bk4819_SetFilterBandwidth(&chip, 2);
    REQUIRE((regs[0x40] & 0x0fff) == 0x269);
    REQUIRE(rxLevel(regs[0x40]) == other);

    /* +6 dB for 6.25 kHz only */
    bk4819_SetFilterBandwidth(&chip, 0);
    REQUIRE((regs[0x43] & 0x0004) == 0);
    bk4819_SetFilterBandwidth(&chip, 2);
    bk4819_SetFilterBandwidth(&chip, 1);
    REQUIRE((regs[0x43] & 0x0004) == 0);
}

TEST_CASE("12.5 and 25 kHz write what they did", "[bk4819]")
{
    regs[0x43] = FM_43;
    regs[0x40] = FM_40;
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
    regs[0x43] = FM_43;
    regs[0x40] = FM_40;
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
