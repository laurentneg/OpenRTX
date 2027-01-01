/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "drivers/baseband/BK4819.h"
#include "interfaces/delays.h"
#include "core/utils.h"

/* One register, chip select by hand: the caller holds the bus */
static uint16_t readRaw(const struct BK4819 *dev, uint8_t reg)
{
    const uint8_t cmd = reg | BK4819_REG_READ;
    uint8_t rx[2];

    gpioPin_clear(&dev->scn);
    delayUs(1);

    spi_send(dev->spi, &cmd, 1);
    spi_receive(dev->spi, rx, sizeof(rx));

    delayUs(1);
    gpioPin_set(&dev->scn);

    return ((uint16_t)rx[0] << 8) | rx[1];
}

static void writeRaw(const struct BK4819 *dev, uint8_t reg, uint16_t data)
{
    const uint8_t cmd = reg | BK4819_REG_WRITE;
    const uint8_t tx[2] = { (data >> 8) & 0xFF, data & 0xFF };

    gpioPin_clear(&dev->scn);
    delayUs(1);

    spi_send(dev->spi, &cmd, 1);
    spi_send(dev->spi, tx, sizeof(tx));

    delayUs(1);
    gpioPin_set(&dev->scn);
}

uint16_t BK4819_readReg(const struct BK4819 *dev, uint8_t reg)
{
    uint16_t value;

    spi_acquire(dev->spi);
    value = readRaw(dev, reg);
    spi_release(dev->spi);
    return value;
}

void BK4819_writeReg(const struct BK4819 *dev, bk4819_reg_t reg, uint16_t data)
{
    spi_acquire(dev->spi);
    writeRaw(dev, reg, data);
    spi_release(dev->spi);
}

uint16_t BK4819_modifyReg(const struct BK4819 *dev, bk4819_reg_t reg,
                          uint16_t clear, uint16_t set)
{
    uint16_t value;

    spi_acquire(dev->spi);
    value = (uint16_t)((readRaw(dev, reg) & ~clear) | set);
    writeRaw(dev, reg, value);
    spi_release(dev->spi);
    return value;
}

/*
 * FM centre in REG_3D after reset, without the high-VCO bit.
 * USB writes 0 and restores this value on the way back to FM.
 */
static uint16_t bk4819_if_normal;

/* FM at 6.25 kHz set, see bk4819_SetFilterBandwidth() */
static bool bk4819_fm625;

/* REG_51 after reset without the tone bits: the CTCSS gain is in it */
static uint16_t bk4819_reg51_reset;

/* REG_51 bits that pick the sub-audio tone */
#define BK4819_REG51_TONE_BITS                                           \
    (BK4819_REG51_TX_CTCDSS_ENABLE | BK4819_REG51_TRANSMIT_NEG_CDCSS_CODE \
     | BK4819_REG51_CTCSCSS_MODE_SEL | BK4819_REG51_CDCSS_BIT_SEL)

void bk4819_init(const struct BK4819 *dev)
{
    /* Configure CS as output, idle high */
    gpioPin_setMode(&dev->scn, OUTPUT);
    gpioPin_set(&dev->scn);

    uint16_t uVar1;
    BK4819_writeReg(dev, BK4819_REG_00, BIT(15)); // Soft Reset
    BK4819_writeReg(dev, BK4819_REG_00, 0);       // Normal operation
    BK4819_writeReg(dev, BK4819_REG_37, 0x1d0f);  // Power mode
    bk4819_fm625 = false;
    bk4819_reg51_reset = BK4819_readReg(dev, BK4819_REG_51)
                       & (uint16_t) ~BK4819_REG51_TONE_BITS;

    /* Rx AGC Gain */
    BK4819_writeReg(dev, BK4819_REG_13, 0x3be);
    BK4819_writeReg(dev, BK4819_REG_12, 0x37b);
    BK4819_writeReg(dev, BK4819_REG_11, 0x27b);
    BK4819_writeReg(dev, BK4819_REG_10, 0x7a);
    BK4819_writeReg(dev, BK4819_REG_14, 0x19);

    BK4819_writeReg(dev, BK4819_REG_49, 0x2a38);
    BK4819_writeReg(dev, BK4819_REG_7B, 0x8420);
    BK4819_writeReg(dev, BK4819_REG_7D, 0xe959); // Mic sensitivity
    BK4819_writeReg(dev, BK4819_REG_48, 0xb3c1); // AF Gains
    BK4819_writeReg(dev, BK4819_REG_1E, 0x4c58);
    BK4819_writeReg(dev, BK4819_REG_1F, 0xa656);
    BK4819_writeReg(dev, BK4819_REG_3E, 0xa037); // Band selection threshold
    BK4819_writeReg(dev, BK4819_REG_3F, 0x07fe); // Interrupt enable
    BK4819_writeReg(dev, BK4819_REG_2A, 0x7fff);
    BK4819_writeReg(dev, BK4819_REG_28, 0x6b00); // Expander
    BK4819_writeReg(dev, BK4819_REG_53, 59000);
    BK4819_writeReg(dev, BK4819_REG_2C, 0x5705);
    BK4819_writeReg(dev, BK4819_REG_4B, 0x7102); // ALC
    uVar1 = BK4819_readReg(dev, BK4819_REG_40);
    BK4819_writeReg(dev, BK4819_REG_40,
                    (uVar1 & 0xf000) | 0x4d2); // RF Tx Deviation
    BK4819_writeReg(dev, BK4819_REG_77, 0x88ef);
    BK4819_writeReg(dev, BK4819_REG_26, 0x13a0);
    BK4819_writeReg(dev, BK4819_REG_4E, 0x6f15); // Squelch
    BK4819_writeReg(dev, BK4819_REG_4F,
                    0x3f3e); // Ex-noise threhold for Squelch

    /* DTMF Symbol 0 - 15 Coefficient */
    BK4819_writeReg(dev, BK4819_REG_09, 0x006f);
    BK4819_writeReg(dev, BK4819_REG_09, 0x106b);
    BK4819_writeReg(dev, BK4819_REG_09, 0x2067);
    BK4819_writeReg(dev, BK4819_REG_09, 0x3062);
    BK4819_writeReg(dev, BK4819_REG_09, 0x4050);
    BK4819_writeReg(dev, BK4819_REG_09, 0x5047);
    BK4819_writeReg(dev, BK4819_REG_09, 0x603a);
    BK4819_writeReg(dev, BK4819_REG_09, 0x702c);
    BK4819_writeReg(dev, BK4819_REG_09, 0x8041);
    BK4819_writeReg(dev, BK4819_REG_09, 0x9037);
    BK4819_writeReg(dev, BK4819_REG_09, 0xa025);
    BK4819_writeReg(dev, BK4819_REG_09, 0xb017);
    BK4819_writeReg(dev, BK4819_REG_09, 0xc0e4);
    BK4819_writeReg(dev, BK4819_REG_09, 0xd0cb);
    BK4819_writeReg(dev, BK4819_REG_09, 0xe0b5);
    BK4819_writeReg(dev, BK4819_REG_09, 0xf09f);

    BK4819_writeReg(dev, BK4819_REG_74,
                    0xfa02); // 3000Hz AF Response coefficient for Tx
    BK4819_writeReg(dev, BK4819_REG_44,
                    0x8f88); // 300Hz AF Response coefficient for Tx
    BK4819_writeReg(dev, BK4819_REG_45,
                    0x3201); // 300Hz AF Response coefficient for Rx
    uVar1 = BK4819_readReg(dev, BK4819_REG_31);
    BK4819_writeReg(dev, BK4819_REG_31,
                    uVar1 & 0xfffffff7);         // Disable Compander Function
    BK4819_writeReg(dev, BK4819_REG_28, 0x6b38); // Expander
    BK4819_writeReg(dev, BK4819_REG_29, 0xb4cb); // Compress
    BK4819_writeReg(
        dev, BK4819_REG_36,
        0xdfbf); // Tx Output power Bias 0xdf = 2,8V PA Tuning 0xbf = Enable PACTKoutput + 7,26dBm
    BK4819_writeReg(dev, BK4819_REG_47, 0x6040); // AF

    /*
     * Let the microphone input bias settle with only the mic ADC enabled,
     * before any audio starts: otherwise the mic AGC can stay at a low gain.
     */
    uint16_t power = BK4819_readReg(dev, BK4819_REG_30);
    BK4819_writeReg(dev, BK4819_REG_30, BK4819_REG30_MIC_ADC_ENABLE);
    delayMs(250);
    BK4819_writeReg(dev, BK4819_REG_30, power);
    bk4819_if_normal = BK4819_readReg(dev, BK4819_REG_3D) & 0x7fffu;
}

uint8_t bk4819_int_get(const struct BK4819 *dev, bk4819_int_t interrupt)
{
    if ((BK4819_readReg(dev, BK4819_REG_0C) & BIT(0x01)) == 0)
        return 0;
    return BK4819_readReg(dev, BK4819_REG_02 & interrupt);
}

void bk4819_int_enable(const struct BK4819 *dev, bk4819_int_t interrupt)
{
    BK4819_writeReg(dev, BK4819_REG_3F,
                    BK4819_readReg(dev, BK4819_REG_3F) | interrupt);
}

void bk4819_int_disable(const struct BK4819 *dev, bk4819_int_t interrupt)
{
    BK4819_writeReg(dev, BK4819_REG_3F,
                    BK4819_readReg(dev, BK4819_REG_3F) & (~interrupt));
}

/*
 * Last frequency passed to bk4819_set_freq, in Hz. bk4819_rx_on uses it
 * to pick the VCO supply. One BK4819 is fitted on the C62.
 */
static uint32_t bk4819_tuned_hz;

/*
 * REG_3D before the high-VCO bit was set, restored when leaving
 * 840 MHz and above. REG_3D is not written on the low bands until
 * that transition has happened.
 */
static uint16_t bk4819_reg3d_saved;
static bool bk4819_high_vco;

/**
 * Above 840 MHz the BK4819 PLL uses the high VCO range. REG_3D bit 15
 * selects it. The frequency word itself stays in units of 10 Hz.
 * Confirm lock on the radio above 840 MHz; REG_3E is left unchanged.
 */
static void bk4819_set_high_vco(const struct BK4819 *dev, bool high)
{
    if (high == bk4819_high_vco)
        return;

    if (high) {
        bk4819_reg3d_saved = BK4819_readReg(dev, BK4819_REG_3D) & 0x7fffu;
        BK4819_writeReg(dev, BK4819_REG_3D, bk4819_reg3d_saved | 0x8000u);
    } else {
        BK4819_writeReg(dev, BK4819_REG_3D, bk4819_reg3d_saved);
    }
    bk4819_high_vco = high;
}

/**
 * Write the 15-bit IF and keep bit 15 with the high VCO. The saved
 * word is what leaving the high band restores, so it must not
 * contain that bit.
 */
static void bk4819_write_if(const struct BK4819 *dev, uint16_t if15)
{
    bk4819_reg3d_saved = if15 & 0x7fffu;
    if (bk4819_high_vco)
        BK4819_writeReg(dev, BK4819_REG_3D,
                        bk4819_reg3d_saved | 0x8000u);
    else
        BK4819_writeReg(dev, BK4819_REG_3D, bk4819_reg3d_saved);
}

void bk4819_set_sideband(const struct BK4819 *dev, int side)
{
    uint16_t if15;

    if (side > 0)
        if15 = 0;
    else
        if15 = bk4819_if_normal;
    bk4819_write_if(dev, if15);
}

static uint16_t bk4819_reg37_for_hz(uint32_t hz)
{
    /* Below 280 MHz the init value; at and above, the UHF value. */
    if (hz < 280000000u)
        return 0x1D0F;
    return 0x1F0F;
}

void bk4819_set_freq(const struct BK4819 *dev, uint32_t freq)
{
    uint32_t hz = freq;

    bk4819_tuned_hz = hz;
    bk4819_set_high_vco(dev, hz >= 840000000u);
    freq = freq / 10; /* Convert to 10 Hz units */
    BK4819_writeReg(dev, BK4819_REG_39, (freq >> 16) & 0xFFFF);
    BK4819_writeReg(dev, BK4819_REG_38, freq & 0xFFFF);
    bk4819_rx_on(dev);
}

void bk4819_retune_rx(const struct BK4819 *dev, uint32_t freq)
{
    uint16_t reg30;

    bk4819_tuned_hz = freq;
    bk4819_set_high_vco(dev, freq >= 840000000u);
    freq = freq / 10; /* Convert to 10 Hz units */
    BK4819_writeReg(dev, BK4819_REG_39, (freq >> 16) & 0xFFFF);
    BK4819_writeReg(dev, BK4819_REG_38, freq & 0xFFFF);
    /*
     * The new frequency is taken on the VCO calibration edge alone. The
     * PLL/VCO bits or no REG_30 write at all leave the old frequency.
     */
    reg30 = BK4819_readReg(dev, BK4819_REG_30);
    BK4819_writeReg(dev, BK4819_REG_30,
                    (uint16_t)(reg30 & ~BK4819_REG30_VCO_CALIBRATION));
    BK4819_writeReg(dev, BK4819_REG_30,
                    (uint16_t)(reg30 | BK4819_REG30_VCO_CALIBRATION));
}

void bk4819_rx_on(const struct BK4819 *dev)
{
    BK4819_writeReg(dev, BK4819_REG_37, bk4819_reg37_for_hz(bk4819_tuned_hz));
    delayUs(1);
    BK4819_writeReg(dev, BK4819_REG_30, BK4819_REG30_AF_DAC_ENABLE);
    BK4819_writeReg(dev, BK4819_REG_30, 0xBFF1);
}

void bk4819_set_modulation(const struct BK4819 *dev, bool is_FM)
{
    BK4819_SetAF(dev, is_FM ? BK4819_AF_TYPE_FM : BK4819_AF_TYPE_AM);
}

void bk4819_tx_on(const struct BK4819 *dev)
{
    BK4819_writeReg(dev, BK4819_REG_30, 0x00); /* reset */
    BK4819_writeReg(
        dev, BK4819_REG_30,
        BK4819_REG30_REVERSE1_ENABLE | BK4819_REG30_REVERSE2_ENABLE
            | BK4819_REG30_VCO_CALIBRATION | BK4819_REG30_MIC_ADC_ENABLE
            | BK4819_REG30_TX_DSP_ENABLE | BK4819_REG30_PLL_VCO_ENABLE
            | BK4819_REG30_PA_GAIN_ENABLE);
}

void bk4819_rtx_off(const struct BK4819 *dev)
{
    BK4819_writeReg(dev, BK4819_REG_30, 0x00); /* reset */
    BK4819_writeReg(dev, BK4819_REG_30, BK4819_REG_30_ENABLE_AF_DAC);
}

/*
 * FM at 6.25 kHz. REG_43, on the fields <14:4>: RF filter 2.0 kHz, 1.7 kHz
 * when the signal is weak (as the UV-K1/K5 firmware sets), TX audio
 * low-pass 2.5 kHz, 12.5 kHz mode. The chip's own 6.25 kHz mode
 * (<5:4> = 1) is not used: on the C62 it drove the discriminator to the
 * rails without a carrier. REG_40: half the deviation word of the other
 * bandwidths, which scales voice, CTCSS and tone burst alike.
 * Half the deviation gives half the audio: the level is made up on the
 * samples (core/fm_narrow.h), not with REG_43 <2>, +6 dB after the
 * demodulator in the same field list: never measured on this radio.
 */
#define BK4819_REG43_FM625_MASK 0x7ff0u
#define BK4819_REG43_FM625      0x1040u
#define BK4819_REG40_DEV_MASK   0x0fffu
#define BK4819_REG40_FM625      0x0269u

/* The two registers of the other bandwidths, kept while 6.25 kHz is set */
static uint16_t bk4819_fm_43;
static uint16_t bk4819_fm_40;

static void bk4819_set_fm625(const struct BK4819 *dev, bool enable)
{
    uint16_t r43 = BK4819_readReg(dev, BK4819_REG_43);
    uint16_t r40 = BK4819_readReg(dev, BK4819_REG_40);

    if (enable && !bk4819_fm625) {
        bk4819_fm_43 = r43;
        bk4819_fm_40 = r40;
    }
    r43 &= (uint16_t) ~BK4819_REG43_FM625_MASK;
    r40 &= (uint16_t) ~BK4819_REG40_DEV_MASK;
    r43 |= enable ? BK4819_REG43_FM625 : bk4819_fm_43 & BK4819_REG43_FM625_MASK;
    r40 |= enable ? BK4819_REG40_FM625 : bk4819_fm_40 & BK4819_REG40_DEV_MASK;
    BK4819_writeReg(dev, BK4819_REG_43, r43);
    BK4819_writeReg(dev, BK4819_REG_40, r40);
    bk4819_fm625 = enable;
}

void bk4819_SetFilterBandwidth(const struct BK4819 *dev, uint8_t bandwidth)
{
    if (bandwidth == 2 || bk4819_fm625)
        bk4819_set_fm625(dev, bandwidth == 2);
    if (bandwidth == 2)
        return;

    uint16_t Value = BK4819_readReg(dev, BK4819_REG_43);
    if (bandwidth) { /* 25kHz */
        BK4819_writeReg(dev, BK4819_REG_43, (Value & ~0x30) | 32);
    } else {         /* 12.5kHz */
        BK4819_writeReg(dev, BK4819_REG_43, (Value & ~0x30) | 0);
    }
}

/*
 * TX gain of a DCS code, the value of the UV-K5 firmware for the same
 * chip. CTCSS keeps the gain REG_51 has after a reset, as it always did.
 */
#define BK4819_CDCSS_TX_GAIN 51u

/* REG_07 for a CTCSS tone in 0.1 Hz: f x 20.64888 with the 26 MHz crystal */
static uint16_t bk4819_ctcss_word(uint16_t frequency)
{
    /* 64 bits: from 104 Hz up the product does not fit in 32 */
    return (uint16_t) ((uint64_t) frequency * 2064888u / 1000000u);
}

void bk4819_enable_tx_ctcss(const struct BK4819 *dev, uint16_t frequency)
{
    BK4819_writeReg(dev, BK4819_REG_51,
                    bk4819_reg51_reset | BK4819_REG51_TX_CTCDSS_ENABLE
                        | BK4819_REG51_CTCSCSS_MODE_SEL);
    BK4819_writeReg(dev, BK4819_REG_07, bk4819_ctcss_word(frequency));
}

void bk4819_enable_rx_ctcss(const struct BK4819 *dev, uint16_t frequency)
{
    BK4819_writeReg(dev, BK4819_REG_51,
                    bk4819_reg51_reset | BK4819_REG51_CTCSCSS_MODE_SEL);
    BK4819_writeReg(dev, BK4819_REG_07, bk4819_ctcss_word(frequency));
}

void bk4819_enable_ctcss2(const struct BK4819 *dev, uint16_t frequency)
{
    uint16_t reg = BK4819_readReg(dev, BK4819_REG_51);
    reg |= BK4819_REG51_TX_CTCDSS_ENABLE | BK4819_REG51_CTCSCSS_MODE_SEL;
    BK4819_writeReg(dev, BK4819_REG_07, frequency | BIT(13));
}

void bk4819_enable_cdcss(const struct BK4819 *dev, uint32_t codeword)
{
    /*
     * CDCSS, 23 bits, positive: an inverted code is loaded inverted, so
     * it is sent as such and received as a positive one. The enable bit
     * is set for RX too. This whole word is the one of the UV-K5
     * firmware, which decodes and sends DCS with the same chip.
     */
    BK4819_writeReg(dev, BK4819_REG_51,
                    BK4819_REG51_TX_CTCDSS_ENABLE
                        | BK4819_REG51_CTCDCSS_TX_GAIN1T(BK4819_CDCSS_TX_GAIN));
    /* 134.4 bit/s */
    BK4819_writeReg(dev, BK4819_REG_07, BITV(2, 13) | 0x0AD7);
    BK4819_writeReg(dev, BK4819_REG_08, codeword & 0xFFF);
    BK4819_writeReg(dev, BK4819_REG_08, BIT(15) | ((codeword >> 12) & 0xFFF));
}

void bk4819_disable_ctdcss(const struct BK4819 *dev)
{
    uint16_t reg = BK4819_readReg(dev, BK4819_REG_51);
    reg &= ~BK4819_REG51_TX_CTCDSS_ENABLE;
    BK4819_writeReg(dev, BK4819_REG_51, reg);
}

bool bk4819_get_cdcss(const struct BK4819 *dev)
{
    return (BK4819_readReg(dev, BK4819_REG_0C) & BK4819_FLAG_CDCSS_PCR) != 0;
}

uint16_t bk4819_get_ctcss(const struct BK4819 *dev)
{
    return BK4819_readReg(dev, BK4819_REG_0C) & BIT(10);
}

void bk4819_enable_vox(const struct BK4819 *dev, uint8_t delay_time,
                       uint8_t interval_time, uint16_t threshold_on,
                       uint16_t threshold_off)
{
    BK4819_writeReg(dev, BK4819_REG_31,
                    BK4819_readReg(dev, BK4819_REG_31) | BIT(2));
    BK4819_writeReg(dev, BK4819_REG_79,
                    BITV(interval_time, 10) | threshold_off);
    BK4819_writeReg(dev, BK4819_REG_46, threshold_on);
}

uint8_t bk4819_get_vox(const struct BK4819 *dev)
{
    return BK4819_readReg(dev, BK4819_REG_0C) & BIT(2);
}

void bk4819_set_Squelch(const struct BK4819 *dev, uint8_t RTSO, uint8_t RTSC,
                        uint8_t ETSO, uint8_t ETSC, uint8_t GTSO, uint8_t GTSC)
{
    BK4819_writeReg(dev, BK4819_REG_78, (RTSO << 8) | RTSC);

    // Only change threshold fields; preserve timing and reserved bits.
    uint16_t value = BK4819_readReg(dev, BK4819_REG_4F);
    BK4819_writeReg(dev, BK4819_REG_4F,
                    (value & 0x8080) | ((ETSC & 0x7f) << 8) | (ETSO & 0x7f));
    value = BK4819_readReg(dev, BK4819_REG_4D);
    BK4819_writeReg(dev, BK4819_REG_4D, (value & 0xff00) | GTSC);
    value = BK4819_readReg(dev, BK4819_REG_4E);
    BK4819_writeReg(dev, BK4819_REG_4E, (value & 0xff00) | GTSO);
}

uint16_t bk4819_get_rssi_raw(const struct BK4819 *dev)
{
    return BK4819_readReg(dev, BK4819_REG_67) & 0x01FF;
}

int16_t bk4819_get_rssi(const struct BK4819 *dev)
{
    return (int16_t)((bk4819_get_rssi_raw(dev) / 2) - 160);
}

/*
 * Manual gain ladder for AM. Index 0 is the stock highest step (REG_13).
 * The last entry is the stock lowest step (REG_10).
 */
static const uint16_t bk4819_am_gain[BK4819_AM_GAIN_STEPS] = {
    0x03BE, 0x037B, 0x033B, 0x02BB, 0x027B, 0x01BB, 0x013B, 0x007A,
};

/*
 * Voice AM. Code 7 is 4.5 kHz and each step is 0.25 kHz, so code 1
 * is 3.0 kHz. Bits 5:4 stay 0 (12.5 kHz mode, width not doubled)
 * and bit 3 stays set. The weak-signal field uses the same code,
 * so a quiet carrier does not open the filter.
 */
#define BK4819_REG43_AM 0x1248
/*
 * REG_2B: bit 8 disables FM de-emphasis. AM is not pre-emphasized.
 * Bits 10 and 9 stay clear, so the 300 Hz high-pass and the 3 kHz
 * low-pass remain on.
 */
#define BK4819_REG2B_AM_MASK 0x0700u
#define BK4819_REG2B_AM 0x0100u
#define BK4819_REG7E_AGC_HOLD 0x8000

static bool bk4819_am_saved;
static uint16_t bk4819_saved_43;
static uint16_t bk4819_saved_2b;
static uint16_t bk4819_saved_7e;
static uint16_t bk4819_saved_13;
static uint16_t bk4819_saved_12;
static uint16_t bk4819_saved_11;
static uint16_t bk4819_saved_10;
static uint16_t bk4819_saved_14;
static uint16_t bk4819_saved_49;

void bk4819_set_manual_gain(const struct BK4819 *dev, uint8_t index)
{
    uint16_t gain;

    if (index >= BK4819_AM_GAIN_STEPS)
        index = BK4819_AM_GAIN_STEPS - 1;
    /*
     * REG_13..REG_10 are the AGC steps. With the hold bit set, write
     * the same word to every step so the chip cannot hop.
     */
    gain = bk4819_am_gain[index];
    BK4819_writeReg(dev, BK4819_REG_13, gain);
    BK4819_writeReg(dev, BK4819_REG_12, gain);
    BK4819_writeReg(dev, BK4819_REG_11, gain);
    BK4819_writeReg(dev, BK4819_REG_10, gain);
}

void bk4819_set_am(const struct BK4819 *dev, bool enable)
{
    uint16_t agc;

    if (enable) {
        if (!bk4819_am_saved) {
            bk4819_saved_43 = BK4819_readReg(dev, BK4819_REG_43);
            bk4819_saved_2b = BK4819_readReg(dev, BK4819_REG_2B);
            bk4819_saved_7e = BK4819_readReg(dev, BK4819_REG_7E);
            bk4819_saved_13 = BK4819_readReg(dev, BK4819_REG_13);
            bk4819_saved_12 = BK4819_readReg(dev, BK4819_REG_12);
            bk4819_saved_11 = BK4819_readReg(dev, BK4819_REG_11);
            bk4819_saved_10 = BK4819_readReg(dev, BK4819_REG_10);
            bk4819_saved_14 = BK4819_readReg(dev, BK4819_REG_14);
            bk4819_saved_49 = BK4819_readReg(dev, BK4819_REG_49);
            bk4819_am_saved = true;
        }
        BK4819_writeReg(dev, BK4819_REG_43, BK4819_REG43_AM);
        agc = (bk4819_saved_2b & (uint16_t) ~BK4819_REG2B_AM_MASK)
            | BK4819_REG2B_AM;
        BK4819_writeReg(dev, BK4819_REG_2B, agc);
        agc = bk4819_saved_7e | BK4819_REG7E_AGC_HOLD;
        BK4819_writeReg(dev, BK4819_REG_7E, agc);
        bk4819_set_manual_gain(dev, BK4819_AM_GAIN_STEPS / 2);
        return;
    }

    if (!bk4819_am_saved)
        return;
    BK4819_writeReg(dev, BK4819_REG_43, bk4819_saved_43);
    BK4819_writeReg(dev, BK4819_REG_2B, bk4819_saved_2b);
    BK4819_writeReg(dev, BK4819_REG_7E, bk4819_saved_7e);
    BK4819_writeReg(dev, BK4819_REG_13, bk4819_saved_13);
    BK4819_writeReg(dev, BK4819_REG_12, bk4819_saved_12);
    BK4819_writeReg(dev, BK4819_REG_11, bk4819_saved_11);
    BK4819_writeReg(dev, BK4819_REG_10, bk4819_saved_10);
    BK4819_writeReg(dev, BK4819_REG_14, bk4819_saved_14);
    BK4819_writeReg(dev, BK4819_REG_49, bk4819_saved_49);
    bk4819_am_saved = false;
}

/*
 * AM gain table, chip AGC (as the UV-K5/K1 custom firmware does).
 * REG_13..REG_10: -7, -24, -43, -58 dB. REG_14 (index -1): 0x0000, the
 * lowest gain the front end has (about -93 dB), so a strong carrier no
 * longer saturates the AM detector.
 * REG_49: AGC high and low thresholds, 50 and 32 instead of the FM 84
 * and 56: the AGC backs off sooner and keeps the envelope in range.
 */
#define BK4819_REG49_AM ((0u << 14) | (50u << 7) | 32u)
#define BK4819_REG7E_AGC_INDEX_MASK 0x7000u
#define BK4819_REG7E_AGC_INDEX_3 0x3000u

void bk4819_set_am_agc(const struct BK4819 *dev)
{
    uint16_t value;

    BK4819_writeReg(dev, BK4819_REG_13, 0x03BE);
    BK4819_writeReg(dev, BK4819_REG_12, 0x037B);
    BK4819_writeReg(dev, BK4819_REG_11, 0x027B);
    BK4819_writeReg(dev, BK4819_REG_10, 0x007A);
    BK4819_writeReg(dev, BK4819_REG_14, 0x0000);
    BK4819_writeReg(dev, BK4819_REG_49, BK4819_REG49_AM);

    value = BK4819_readReg(dev, BK4819_REG_7E);
    value &= (uint16_t) ~(BK4819_REG7E_AGC_HOLD | BK4819_REG7E_AGC_INDEX_MASK);
    value |= BK4819_REG7E_AGC_INDEX_3;
    BK4819_writeReg(dev, BK4819_REG_7E, value);
}

/*
 * AM software AGC, after the "AM fix" of the UV-K5/K1 custom firmware
 * (OneOfEleven). The chip AGC follows the AM envelope: on a strong
 * carrier or loud speech it drops the gain by tens of dB, the RSSI
 * (read after the gain) falls with it and the RF squelch closes. Here
 * the chip AGC is held on REG_13 and the gain is set from the RSSI:
 * fast down when the RSSI goes above the target, up again after a hold.
 *
 * REG_13 fields: LNA short (9:8) 0/-28, 1/-24, 2/-19, 3/0 dB; LNA (7:5)
 * -24, -19, -14, -9, -6, -4, -2, 0 dB; mixer (4:3) -8, -6, -3, 0 dB;
 * PGA (2:0) -33, -27, -21, -15, -9, -6, -3, 0 dB. Steps of 3 or 4 dB,
 * front end cut first. The last step is the stock 0x03BE (-7 dB), the
 * highest gain AM had so far: weak signals are unchanged.
 */
static const struct {
    uint16_t reg;
    int8_t db;
} bk4819_am_fix_table[] = {
    { 0x0000, -93 }, { 0x0100, -89 }, { 0x0028, -86 }, { 0x0101, -83 },
    { 0x0029, -80 }, { 0x0102, -77 }, { 0x002A, -74 }, { 0x0103, -71 },
    { 0x002B, -68 }, { 0x0104, -65 }, { 0x0105, -62 }, { 0x0106, -59 },
    { 0x0107, -56 }, { 0x002F, -53 }, { 0x0037, -50 }, { 0x003F, -47 },
    { 0x014F, -44 }, { 0x0157, -41 }, { 0x015F, -38 }, { 0x00B7, -35 },
    { 0x00BF, -32 }, { 0x01D7, -29 }, { 0x01DF, -26 }, { 0x02BF, -23 },
    { 0x034F, -20 }, { 0x0357, -17 }, { 0x035F, -14 }, { 0x03CE, -11 },
    { 0x03BE, -7 },
};

#define BK4819_AM_FIX_STEPS                                                    \
    (sizeof(bk4819_am_fix_table) / sizeof(bk4819_am_fix_table[0]))
#define BK4819_AM_FIX_TOP (BK4819_AM_FIX_STEPS - 1)
/* RSSI target, raw units (0.5 dB, dBm + 160): -89 dBm, where the AM
 * detector starts to saturate. */
#define BK4819_AM_FIX_TARGET ((-89 + 160) * 2)
/* Above this excess (dB) jump straight to the right step, 8 dB short. */
#define BK4819_AM_FIX_JUMP_DB 10
/* Gain goes back up only 7 dB or more below the target ... */
#define BK4819_AM_FIX_HYST_DB 6
/* ... and 300 ms after the last cut or the last level near the target. */
#define BK4819_AM_FIX_HOLD_MS 300

static uint8_t bk4819_am_fix_index = BK4819_AM_FIX_TOP;
static uint16_t bk4819_am_fix_prev_rssi;
static uint16_t bk4819_am_fix_hold;

static void bk4819_am_fix_write(const struct BK4819 *dev)
{
    BK4819_writeReg(dev, BK4819_REG_13,
                    bk4819_am_fix_table[bk4819_am_fix_index].reg);
}

void bk4819_am_fix_start(const struct BK4819 *dev)
{
    uint16_t value;

    bk4819_am_fix_index = BK4819_AM_FIX_TOP;
    bk4819_am_fix_prev_rssi = 0;
    bk4819_am_fix_hold = 0;
    bk4819_am_fix_write(dev);

    /* Chip AGC held on index 3, the REG_13 step. */
    value = BK4819_readReg(dev, BK4819_REG_7E);
    value &= (uint16_t) ~BK4819_REG7E_AGC_INDEX_MASK;
    value |= BK4819_REG7E_AGC_HOLD | BK4819_REG7E_AGC_INDEX_3;
    BK4819_writeReg(dev, BK4819_REG_7E, value);
}

void bk4819_am_fix_tick(const struct BK4819 *dev, uint16_t elapsed_ms)
{
    uint16_t raw = bk4819_get_rssi_raw(dev);
    uint8_t index = bk4819_am_fix_index;
    uint16_t rssi;
    int diff;

    rssi = (bk4819_am_fix_prev_rssi > 0)
         ? (uint16_t) ((bk4819_am_fix_prev_rssi + raw) / 2u)
         : raw;
    bk4819_am_fix_prev_rssi = raw;
    diff = ((int) rssi - BK4819_AM_FIX_TARGET) / 2;

    if (bk4819_am_fix_hold > elapsed_ms)
        bk4819_am_fix_hold -= elapsed_ms;
    else
        bk4819_am_fix_hold = 0;

    if (diff > 0) {
        if (diff >= BK4819_AM_FIX_JUMP_DB) {
            int want = bk4819_am_fix_table[index].db - diff + 8;

            while (index > 0 && bk4819_am_fix_table[index].db > want)
                index--;
        } else if (index > 0) {
            index--;
        }
    }

    if (index != bk4819_am_fix_index || diff >= -BK4819_AM_FIX_HYST_DB)
        bk4819_am_fix_hold = BK4819_AM_FIX_HOLD_MS;
    else if (bk4819_am_fix_hold == 0 && index < BK4819_AM_FIX_TOP)
        index++;

    if (index != bk4819_am_fix_index) {
        bk4819_am_fix_index = index;
        bk4819_am_fix_write(dev);
    }
}

int bk4819_am_fix_cut_db(void)
{
    return bk4819_am_fix_table[BK4819_AM_FIX_TOP].db
         - bk4819_am_fix_table[bk4819_am_fix_index].db;
}

/*
 * USB/LSB: the chip AGC with the AM gain table and thresholds.
 * The fixed SSB gain held before, 0x013B on every step, is -58 dB (LNA
 * short -24, LNA -19, mixer 0, PGA -15): nothing came out of it. The FM
 * table and thresholds (84/56), as the UV-K1/K5 firmware uses for USB,
 * drove the product detector to the codec rails (tested 8/12/2026): that
 * firmware feeds its speaker straight from the chip, the C62 goes through
 * the codec ADC. The AM thresholds (50/32) keep the IF 34 dB lower, and the
 * AM detector output at that level fits the codec on the same AF gains.
 */
void bk4819_set_ssb_agc(const struct BK4819 *dev)
{
    bk4819_set_am_agc(dev);
}

uint16_t bk4819_get_mic_level(const struct BK4819 *dev)
{
    /* bits 6:0 of AF TX/RX Input Amplitude */
    return (BK4819_readReg(dev, 0x6f) & 0x7f) * 2;
}

/* Bits 13:1 as every UV-K5 firmware writes them, undocumented */
#define BK4819_REG32_FREQ_SCAN 0x0244

void bk4819_enable_freq_scan(const struct BK4819 *dev, uint8_t scan_time)
{
    BK4819_writeReg(dev, BK4819_REG_32,
                    (uint16_t)(BITV(scan_time & 3u, 14)
                               | BK4819_REG32_FREQ_SCAN | 0x01));
}

void bk4819_disable_freq_scan(const struct BK4819 *dev)
{
    BK4819_writeReg(dev, BK4819_REG_32, BK4819_REG32_FREQ_SCAN);
}

bool bk4819_get_scan_freq(const struct BK4819 *dev, uint32_t *freq)
{
    uint16_t high = BK4819_readReg(dev, BK4819_REG_0D);

    if (high & BIT(15)) /* Still counting */
        return false;
    *freq = (((uint32_t)(high & 0x7ff) << 16)
             | BK4819_readReg(dev, BK4819_REG_0E))
          * 10u;
    return true;
}

void BK4819_SetAF(const struct BK4819 *dev, uint8_t AF)
{
    /* Preserve polarity and TX filter bypass when muting/unmuting RX. */
    uint16_t value = BK4819_readReg(dev, BK4819_REG_47);
    BK4819_writeReg(dev, BK4819_REG_47,
                    (value & ~0x0f00u) | ((AF & 0x0fu) << 8));
}

/* Flat audio fields: flat values and the values bk4819_init() leaves */
static const struct {
    bk4819_reg_t reg;
    uint16_t mask;
    uint16_t flat;
    uint16_t fm;
} flatAudioFields[] = {
    { BK4819_REG_2B, 0x0707, 0x0707, 0x0000 }, /* Speech filters, emphasis */
    { BK4819_REG_31, 0x000c, 0x0000, 0x0000 }, /* Compander and VOX */
    { BK4819_REG_47, 0x0001, 0x0001, 0x0000 }, /* TX filter bypass */
    { BK4819_REG_4B, 0x0020, 0x0020, 0x0000 }, /* ALC disable */
    { BK4819_REG_50, 0x8000, 0x0000, 0x0000 }, /* AF TX mute (BeepStop) */
    { BK4819_REG_70, 0x8080, 0x0000, 0x0000 }, /* Tone generators */
    { BK4819_REG_7E, 0x003f, 0x0000, 0x002e }, /* TX and RX DC filters */
};

void bk4819_setFlatAudio(const struct BK4819 *dev, bool enable)
{
    for (size_t i = 0; i < ARRAY_SIZE(flatAudioFields); i++) {
        const bk4819_reg_t reg = flatAudioFields[i].reg;
        uint16_t value = BK4819_readReg(dev, reg) & ~flatAudioFields[i].mask;
        value |= enable ? flatAudioFields[i].flat : flatAudioFields[i].fm;
        BK4819_writeReg(dev, reg, value);
    }
}

__inline uint16_t scale_freq(const uint16_t freq)
{
    return (((uint32_t)freq * 1048576u) + 50000u) / 100000u; /* with rounding */
}

void BK4819_BeepStart(const struct BK4819 *dev, uint16_t Frequency,
                      bool bTuningGainSwitch)
{
    (void)bTuningGainSwitch;
    BK4819_writeReg(dev, BK4819_REG_50, 0x3B20);
    BK4819_SetAF(dev, 3); /* AF Beep */
    uint16_t ToneConfig = BK4819_REG_70_ENABLE_TONE1;
    ToneConfig |= 96u << BK4819_REG_70_SHIFT_TONE1_TUNING_GAIN;
    BK4819_writeReg(dev, BK4819_REG_70, ToneConfig);

    BK4819_writeReg(dev, BK4819_REG_71, scale_freq(Frequency));
    BK4819_writeReg(dev, BK4819_REG_30, 0);
    BK4819_writeReg(dev, BK4819_REG_30,
                    BK4819_REG_30_ENABLE_AF_DAC | BK4819_REG_30_ENABLE_DISC_MODE
                        | BK4819_REG_30_ENABLE_TX_DSP);
    BK4819_writeReg(dev, BK4819_REG_50, 0x3B20);
}

void BK4819_BeepStop(const struct BK4819 *dev)
{
    BK4819_writeReg(dev, BK4819_REG_50, 0xBB20);
}
