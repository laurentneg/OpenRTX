/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <interfaces/nvmem.h>

#include <hwconfig.h>
#include <interfaces/nvmem.h>
#include <interfaces/radio.h>
#include <interfaces/delays.h>
#include <core/utils.h>

#include <string>

#include "drivers/baseband/BK4819.h"
#include "drivers/baseband/c62_tx_power.h"
#include "drivers/audio/csk6_codec.h"
#include "radioUtils.h"
#include "core/fm_tone.h"
#include "core/freq_limits.h"
#ifdef C62_BASEBAND_DUMP
#include "../audio/baseband_dump_c62.h"
#endif

#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>

/**
 * Set TX power using PWM on pin A03
 * PWM Period: 1000us (1kHz), adjustable duty cycle for power level
 *
 * @param power_percent: 0-100 (0 = min power, 100 = max power)
 */
static void set_tx_power(uint8_t power_percent)
{
    //TODO: Check if this works... May need to adjust mapping of
    // power_percent to duty cycle based on actual power output
    // vs duty cycle curve of the PA, and also consider frequency
    // dependence of PA efficiency

    // Calculate duty cycle (1000us period = 1kHz)
    uint32_t period_us = 1000; // 1kHz PWM frequency
    uint32_t pulse_us = (period_us * power_percent) / 100;

    int ret = pwm_set_dt(&pwm_rf_apc, PWM_USEC(period_us), PWM_USEC(pulse_us));

    if (ret < 0) {
        printk("Failed to set TX power PWM: %d\n", ret);
    }
}

static const rtxStatus_t
    *config; // Pointer to data structure with radio configuration

/*
 * The frequency the transmitter is tuned to: the channel's, moved by
 * the TX frequency correction (a hotspot or receiver off frequency).
 * The receiver, the band check and the protocols keep the channel's.
 */
static freq_t txTuning()
{
    int64_t hz = (int64_t) config->txFrequency + config->txFreqCorr;

    return hz < 0 ? 0 : (freq_t) hz;
}

static enum opstatus radioStatus; // Current operating status

/*
 * Fine RX tuning offset, Hz, added to the channel frequency: for tests and
 * a frequency correction loop. See c62_setRxOffset().
 */
static volatile int32_t rxOffset;
static enum opmode radioMode; // Current operating mode
static bool toneBurstOn;          // FM tone burst being sent
static enum opmode rxTunedMode;   // radioMode at the last radio_enableRx()
static bool rxTunedUhf;           // UHF LNA chosen by that enableRx()
static freq_t lastTxFrequency;    // TX frequency set up last

/* Manual AM gain index, kept for AM. Index 0 is the most sensitive step. */
static uint8_t amGain = BK4819_AM_GAIN_STEPS / 2;

#define C62_LNA_SPLIT_HZ 280000000u

/*
 * BK4819 REG_43 for M17 RX, written whole (see the V3 register list):
 *   <14:12> RF filter bandwidth, 7 = 4.5 kHz (the widest)
 *   <11:9>  RF filter bandwidth used when the signal is weak, same table.
 *           Leaving it narrower than <14:12> makes the chip narrow the
 *           channel filter at low SNR, so set it to the same value.
 *   <8:6>   AF TX LPF2, TX only
 *   <5:4>   BW mode: 0 = 12.5 kHz, 1 = 6.25 kHz, 2 = 25 kHz. <5> doubles
 *           the RF filter bandwidths and the IF (REG_3D).
 *   <3>     undocumented, 1 in every known firmware
 *   <2>     +6 dB after FM demodulation
 *
 * 0x7808: 4.5 kHz / weak 3.75 kHz, 12.5 kHz mode (M17 default)
 * 0x7828: 4.5 kHz / weak 3.75 kHz, 25 kHz mode (doubled)
 * 0x7e28: 4.5 kHz / weak 4.5 kHz,  25 kHz mode (widest documented setting)
 */
#ifdef C62_WIDE_RX
#define C62_M17_RX_REG43 0x7e28
#else
#define C62_M17_RX_REG43 0x7808
#endif

/* Read by the baseband dump: the REG_43 value currently in use for RX */
extern "C" {
volatile uint16_t c62_rx_reg43 = C62_M17_RX_REG43;
}

#ifdef C62_REG43_SWEEP
/*
 * Cycle REG_43 through these values in M17 RX, C62_REG43_SWEEP_MS each, to
 * measure them with a fixed test signal. Each dump packet carries the value
 * in use. The last three have undocumented bits set. The sweep clock only
 * runs while the dump records, so with the default dwell one 10.4 s burst
 * covers all seven values.
 */
static const uint16_t reg43Sweep[] = {
    0x7808, // M17 default, 12.5 kHz
    0x7828, // 25 kHz, weak-signal filter 3.75 kHz
    0x7e28, // 25 kHz, weak-signal filter 4.5 kHz
    0x7e2c, // as above, +6 dB after demodulation
    0x7e38, // BW mode 3 (undocumented)
    0x7e20, // bit 3 cleared (undocumented)
    0xfe28, // bit 15 set (undocumented)
};
#ifndef C62_REG43_SWEEP_MS
#define C62_REG43_SWEEP_MS 1400
#endif
static size_t reg43SweepIndex;
static int64_t reg43SweepLast;    // Uptime at the previous check
static int64_t reg43SweepElapsed; // Recorded time on the current value
static bool reg43SweepStarted;
#endif

/*
 * C62 BK4819 fields for M17, on top of bk4819_setFlatAudio(): RX and TX
 * values, and the bits that keep their FM value in TX. M17 RX uses AF bypass,
 * REG_47 bit 1 and RX gain2 0x3f, see
 * https://wiki.m17foundation.org/index.php?title=A36Plus
 * The FM values are saved when entering M17 and restored when leaving.
 */
static const struct {
    bk4819_reg_t reg;
    uint16_t mask;
    uint16_t rx;
    uint16_t tx;
    uint16_t txFm;
} m17Fields[] = {
    // TX deviation on, raw value 0x582 (not Hz) for the TX DAC gain in
    // hwconfig.h
    { BK4819_REG_40, 0x1fff, 0x1582, 0x1582, 0x0000 },
    // TX: 4.5 kHz RF / 3.75 kHz weak-signal filter, 12.5 kHz channel.
    // RX: overwritten with c62_rx_reg43 by applyM17Fields()
    { BK4819_REG_43, 0x7ffc, 0x7808, 0x7808, 0x0000 },
    { BK4819_REG_47, 0x0002, 0x0002, 0x0000, 0x0002 }, // Bit 1
    // RX gain1 -6 dB, RX gain2 0x3f
    { BK4819_REG_48, 0x0ff0, 0x07f0, 0x0400, 0x03f0 },
    { BK4819_REG_7D, 0x001f, 0x0000, 0x0000, 0x0000 }, // Minimum mic gain
    { BK4819_REG_7E, 0x8000, 0x0000, 0x8000, 0x0000 }, // AGC fix mode in TX
};

static uint16_t fmFields[ARRAY_SIZE(m17Fields)];

/**
 * Digital modes receive through the flat, wide M17 audio path: M17, and
 * TETRA (receive only). Auto (receive only) listens there for every
 * mode, FM included.
 */
static bool flatMode(enum opmode mode)
{
    return (mode == OPMODE_M17) || (mode == OPMODE_TETRA)
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
        || (mode == OPMODE_DSTAR) || (mode == OPMODE_NXDN)
        || (mode == OPMODE_DPMR) || (mode == OPMODE_YSF)
        || (mode == OPMODE_DMR)
#endif
#ifdef CONFIG_P25_RX
        || (mode == OPMODE_P25)
#endif
#ifdef CONFIG_DVAUTO
        || (mode == OPMODE_AUTO)
#endif
#ifdef CONFIG_APPS
        /*
         * Apps get the unfiltered, wide receive (M20 chips at 9600/s,
         * POCSAG, AFSK) and send samples, flat, M17 deviation word.
         */
        || (mode == OPMODE_APP)
#endif
        ;
}

/*
 * AM, USB and LSB share the envelope receive path. AM runs the chip AGC
 * (bk4819_set_am_agc()); USB and LSB hold a manual gain. Sideband is RX
 * only.
 */
static bool envelopeMode(enum opmode mode)
{
    return mode == OPMODE_AM || mode == OPMODE_USB || mode == OPMODE_LSB;
}

static bool sidebandMode(enum opmode mode)
{
    return mode == OPMODE_USB || mode == OPMODE_LSB;
}

/*
 * USB/LSB: REG_48 AF RX gain-1 (bits 11:10) at -6 dB, on top of the AM
 * AGC: the product detector is hotter than the AM one. The value before
 * is saved on entering USB/LSB and restored on leaving, so AM and every
 * other mode keep their AF gains.
 */
#define C62_SSB_REG48_GAIN1_MASK 0x0c00u
#define C62_SSB_REG48_GAIN1 0x0400u
static uint16_t ssbSavedReg48;
static bool ssbReg48Saved;

#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
#define C62_DV_REG43_125 0x7808
#define C62_DV_REG43_625 0x7818

static bool dvMode(enum opmode mode)
{
    return (mode == OPMODE_DSTAR) || (mode == OPMODE_NXDN) ||
           (mode == OPMODE_DPMR) || (mode == OPMODE_YSF) ||
           (mode == OPMODE_DMR)
#ifdef CONFIG_P25_RX
           /* P25 transmits through dv_link like C4FM */
           || (mode == OPMODE_P25)
#endif
           ;
}

/*
 * TX deviation word. M17 (validated) puts 23000 counts at 2400 Hz with
 * 0x582. C4FM wide needs +-2700 Hz outer symbols: the word goes up by
 * 2700/2400 (0x633) and the samples keep the M17 peak (23000 counts at
 * 2700 Hz), narrow halves the samples. Words from 0x7c0 up gave
 * garbled or no audio on the FT5D (0x7c0, 0x843, 0xf80 tried).
 * DMR uses the C4FM word too, with samples scaled to 1944 Hz, P25
 * with samples scaled to 1800 Hz, and NXDN 12.5 kHz with samples scaled
 * to 2400 Hz.
 * The other modes keep 0x582.
 */
/* NXDN 12.5 kHz (4800 sym/s), from bit 6 of the channel's NXDN byte. */
static bool dvNxdn96(void)
{
    return radioMode == OPMODE_NXDN && config != NULL &&
           (config->dv.nxdn_96 & 0x40u) != 0;
}

static uint16_t dvDeviationWord(void)
{
    if (radioMode == OPMODE_YSF || radioMode == OPMODE_DMR || dvNxdn96())
        return 0x1633u;
#ifdef CONFIG_P25_RX
    if (radioMode == OPMODE_P25)
        return 0x1633u;
#endif
    return 0x1582u;
}

static bool dvNarrow(void)
{
    if (dvNxdn96())
        return false;
    if (radioMode == OPMODE_DPMR || radioMode == OPMODE_NXDN)
        return true;
    return false;
}
#endif

/**
 * Apply the M17 audio settings for receiving or transmitting.
 *
 * @param transmit: true for TX, false for RX.
 */
static void applyM17Fields(bool transmit)
{
    bk4819_setFlatAudio(&c62_bk4819, true);

    for (size_t i = 0; i < ARRAY_SIZE(m17Fields); i++) {
        const auto &field = m17Fields[i];
        uint16_t value = BK4819_readReg(&c62_bk4819, field.reg) & ~field.mask;
        value |= transmit ? field.tx | (fmFields[i] & field.txFm) : field.rx;
        BK4819_writeReg(&c62_bk4819, field.reg, value);
    }

    if (!transmit)
        BK4819_writeReg(&c62_bk4819, BK4819_REG_43, c62_rx_reg43);

#ifdef C62_TETRA_IF_DC_FILTER
    /*
     * TETRA receive: re-enable the RX IF DC filter (REG_7E<2:0>, default
     * 0b110) that the flat audio mode bypasses. With it off, the IF DC
     * offset of this low-IF receiver reaches the demodulator as a tone at
     * the IF (16.9 kHz in 25 kHz mode), one-sided: it distorts the +3pi/4
     * symbols much more than the -3pi/4 ones. The wanted signal is centred
     * on the IF, so filtering DC at the IF input does not touch it.
     */
    if (!transmit && radioMode == OPMODE_TETRA) {
        uint16_t value = BK4819_readReg(&c62_bk4819, BK4819_REG_7E);
        BK4819_writeReg(&c62_bk4819, BK4819_REG_7E, (value & ~0x0007) | 0x0006);
    }
#endif

#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
    if (dvMode(radioMode) && transmit) {
        uint16_t value;

        /*
         * Same deviation word as M17 (0x1582). A smaller word that
         * clears bit 12 leaves a carrier and no modulation.
         */
        value = BK4819_readReg(&c62_bk4819, BK4819_REG_40);
        BK4819_writeReg(&c62_bk4819, BK4819_REG_40,
                        (value & ~0x1fffu) | dvDeviationWord());
        if (dvNarrow()) {
            value = BK4819_readReg(&c62_bk4819, BK4819_REG_43);
            BK4819_writeReg(&c62_bk4819, BK4819_REG_43,
                            (value & ~0x0030u) | 0x0010u);
        }
    }
#endif
}

/* The BK4819 GPIOs to control the C62 LNA and PA */
enum {
    GPIO_VHF_RX_LNA = 0,
    GPIO_UHF_RX_LNA,
    GPIO_VHF_TX_PA,
    GPIO_UHF_TX_PA,
    GPIO_ALC_TX_LED
};

void radio_init(const rtxStatus_t *rtxState)
{
    config = rtxState;
    radioStatus = OFF;
    radioMode = OPMODE_FM;

    BK4819_SetAF(&c62_bk4819, 0);

    gpioDev_setMode(&c62_bk4819_gpio, GPIO_VHF_RX_LNA, OUTPUT_ACTIVE_LOW);
    gpioDev_setMode(&c62_bk4819_gpio, GPIO_UHF_RX_LNA, OUTPUT_ACTIVE_LOW);
    gpioDev_setMode(&c62_bk4819_gpio, GPIO_VHF_TX_PA, OUTPUT);
    gpioDev_setMode(&c62_bk4819_gpio, GPIO_UHF_TX_PA, OUTPUT);
    gpioDev_setMode(&c62_bk4819_gpio, GPIO_ALC_TX_LED, OUTPUT);
}

void radio_terminate()
{
}

void radio_tuneVcxo(const int16_t vhfOffset, const int16_t uhfOffset)
{
    (void)vhfOffset;
    (void)uhfOffset;
}

extern "C" void csk6_set_voice_kind(int kind);
extern "C" void csk6_set_fm_narrow(bool on);
#ifdef C62_AM_DIAG
extern "C" void csk6_am_diag_take(int *peak, int *clips);
#endif

/*
 * 0 = FM or digital, 1 = AM low-pass, 2 = LSB (invert then attenuate),
 * 3 = USB (attenuate). The BK4819 baseband output clips the codec
 * if it is played at the FM level.
 */
static int radio_voice_filter(void)
{
    if (radioMode == OPMODE_AM)
        return 1;
    if (radioMode == OPMODE_LSB)
        return 2;
    if (radioMode == OPMODE_USB)
        return 3;
    return 0;
}

/* Level of the voice for the width of the channel, FM only. */
static void setFmWidth(void)
{
    csk6_set_fm_narrow(radioMode == OPMODE_FM && config != NULL
                       && config->bandwidth == BW_6_25);
}

void radio_setOpmode(const enum opmode mode)
{
    if (mode == radioMode)
        return;

    // The core calls this before disabling the old mode: unkey first
    radio_disableRtx();
    radio_disableAfOutput();

    if (flatMode(radioMode)) {
        for (size_t i = 0; i < ARRAY_SIZE(m17Fields); i++) {
            const auto &field = m17Fields[i];
            uint16_t value = BK4819_readReg(&c62_bk4819, field.reg);
            BK4819_writeReg(&c62_bk4819, field.reg,
                            (value & ~field.mask) | fmFields[i]);
        }
        bk4819_setFlatAudio(&c62_bk4819, false);
    }

    if (sidebandMode(radioMode) && !sidebandMode(mode) && ssbReg48Saved) {
        BK4819_writeReg(&c62_bk4819, BK4819_REG_48, ssbSavedReg48);
        ssbReg48Saved = false;
    }

    if (envelopeMode(radioMode) && !envelopeMode(mode)) {
        bk4819_set_am(&c62_bk4819, false);
        bk4819_set_sideband(&c62_bk4819, 0);
        /* AFC back on, so every other mode finds it as before. */
        BK4819_writeReg(&c62_bk4819, BK4819_REG_73,
                        BK4819_readReg(&c62_bk4819, BK4819_REG_73)
                        & (uint16_t) ~(1u << 4));
    }

    // Save the FM values; radio_enableRx/Tx() apply the M17 ones
    if (flatMode(mode)) {
        for (size_t i = 0; i < ARRAY_SIZE(m17Fields); i++) {
            const auto &field = m17Fields[i];
            fmFields[i] = BK4819_readReg(&c62_bk4819, field.reg) & field.mask;
        }
    }

    radioMode = mode;
    csk6_set_voice_kind(radio_voice_filter());
    setFmWidth(); // Off when leaving FM, before any audio of the new mode
}

/* The 23 bits of a DCS code given as fm_tone_value() */
static uint32_t dcsWord(uint16_t tone)
{
    return dcs_codeword(tone & 0777u, (tone & FM_DCS_INVERTED) != 0);
}

bool radio_checkRxDigitalSquelch()
{
    if (config->rxToneEn && config->rxDcs)
        return bk4819_get_cdcss(&c62_bk4819);
    return bk4819_get_ctcss(&c62_bk4819);
}

void radio_enableAfOutput()
{
    if (flatMode(radioMode))
        BK4819_SetAF(&c62_bk4819, BK4819_AF_TYPE_BYPASS);
    else if (radioMode == OPMODE_USB || radioMode == OPMODE_LSB)
        BK4819_SetAF(&c62_bk4819, BK4819_AF_TYPE_BASEBAND2);
    else if (radioMode == OPMODE_AM)
        BK4819_SetAF(&c62_bk4819, BK4819_AF_TYPE_AM);
    else
        bk4819_set_modulation(&c62_bk4819, true);
}

void radio_disableAfOutput()
{
    BK4819_SetAF(&c62_bk4819, 0);
}

void radio_enableRx()
{
    if (toneBurstOn) {
        BK4819_writeReg(&c62_bk4819, BK4819_REG_70, 0);
        toneBurstOn = false;
    }
    gpioDev_clear(&c62_bk4819_gpio, GPIO_VHF_RX_LNA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_UHF_RX_LNA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_VHF_TX_PA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_UHF_TX_PA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_ALC_TX_LED);

    //Before enable RX path delay to allow hardware to settle
    delayMs(5);

    if (config->rxFrequency < C62_LNA_SPLIT_HZ) {
        gpioDev_set(&c62_bk4819_gpio, GPIO_VHF_RX_LNA);
    } else {
        gpioDev_set(&c62_bk4819_gpio, GPIO_UHF_RX_LNA);
    }

    {
        int64_t tune = (int64_t) config->rxFrequency + rxOffset;

        /*
         * LSB reuses the USB detector and shifts the LO down by the
         * voice bandwidth. Flat modes stay on the displayed frequency.
         */
        if (radioMode == OPMODE_LSB)
            tune -= 3000;
        if (tune < 0)
            tune = 0;
        bk4819_set_freq(&c62_bk4819, (uint32_t) tune);
    }

    /*
     * NXDN 6.25 kHz used to select REG_43 0x7818. On this radio that
     * bandwidth mode drives the discriminator to the ADC rails even
     * with no carrier, so a real signal has no eye left. M17 receives
     * on the wide flat filter; ±1050 Hz still fits in it.
     */
    c62_rx_reg43 = C62_M17_RX_REG43;

    if (flatMode(radioMode)) {
        applyM17Fields(false);
    } else if (envelopeMode(radioMode)) {
        amGain = BK4819_AM_GAIN_STEPS / 2;
        bk4819_set_am(&c62_bk4819, true);
        if (radioMode == OPMODE_USB || radioMode == OPMODE_LSB) {
            /*
             * Chip AGC, AM table: the fixed -58 dB gain held before left
             * nothing audible, the FM table saturated the codec.
             */
            bk4819_set_ssb_agc(&c62_bk4819);
            if (!ssbReg48Saved) {
                ssbSavedReg48 = BK4819_readReg(&c62_bk4819, BK4819_REG_48);
                ssbReg48Saved = true;
            }
            BK4819_writeReg(&c62_bk4819, BK4819_REG_48,
                            (ssbSavedReg48 & ~C62_SSB_REG48_GAIN1_MASK)
                            | C62_SSB_REG48_GAIN1);
            bk4819_set_sideband(&c62_bk4819, 1);
        } else {
            bk4819_set_sideband(&c62_bk4819, 0);
            /*
             * Software AGC (radio_amAgcTick()). The chip AGC followed the
             * speech envelope: loud speech or a near AM station cut the
             * gain, the RSSI fell with it and the squelch closed.
             */
            bk4819_am_fix_start(&c62_bk4819);
        }
    } else {
        bk4819_SetFilterBandwidth(&c62_bk4819, config->bandwidth);
        setFmWidth();
        if (config->rxToneEn && config->rxDcs)
            bk4819_enable_cdcss(&c62_bk4819, dcsWord(config->rxTone));
        else if (config->rxToneEn)
            bk4819_enable_rx_ctcss(&c62_bk4819, config->rxTone);
    }

    /*
     * REG_73 bit 4 disables the AFC. It pulled AM and sideband audio
     * towards the carrier or the voice, a warble on USB/LSB. The
     * UV-K1/K5 v3 firmware turns it off outside FM; M17 and the other
     * flat modes keep the value they had.
     */
    if (!flatMode(radioMode)) {
        uint16_t r73 = BK4819_readReg(&c62_bk4819, BK4819_REG_73);

        if (envelopeMode(radioMode))
            r73 |= (uint16_t) (1u << 4);
        else
            r73 &= (uint16_t) ~(1u << 4);
        BK4819_writeReg(&c62_bk4819, BK4819_REG_73, r73);
    }

    bk4819_rx_on(&c62_bk4819);
    radioStatus = RX;
    rxTunedMode = radioMode;
    rxTunedUhf = config->rxFrequency >= C62_LNA_SPLIT_HZ;
}

/*
 * Spectrum sweep: only the synthesizer is rewritten (REG_38/39, then the
 * VCO supply and the REG_30 RX enable through bk4819_set_freq()). The
 * switches, filter and mode set by the last radio_enableRx() stay, so
 * this needs RX in the same mode on the same LNA; else enableRx in full.
 */
bool radio_tuneRxFast(void)
{
    bool uhf = config->rxFrequency >= C62_LNA_SPLIT_HZ;
    int64_t tune = (int64_t) config->rxFrequency + rxOffset;

    if (radioStatus != RX || toneBurstOn || rxTunedMode != radioMode ||
        uhf != rxTunedUhf)
        return false;
    if (radioMode == OPMODE_LSB)
        tune -= 3000;
    if (tune < 0)
        tune = 0;
    bk4819_retune_rx(&c62_bk4819, (uint32_t) tune);
    return true;
}

/*
 * Frequency counter, for the close call search. Only the front end is
 * switched: its amplifier chooses the band the counter hears. The UV-K5
 * firmware counts with both amplifiers off, for a radio held against it.
 */
bool radio_freqCounterStart(bool uhf)
{
    if (radioStatus != RX)
        return false;
    if (uhf) {
        gpioDev_clear(&c62_bk4819_gpio, GPIO_VHF_RX_LNA);
        gpioDev_set(&c62_bk4819_gpio, GPIO_UHF_RX_LNA);
    } else {
        gpioDev_clear(&c62_bk4819_gpio, GPIO_UHF_RX_LNA);
        gpioDev_set(&c62_bk4819_gpio, GPIO_VHF_RX_LNA);
    }
    bk4819_enable_freq_scan(&c62_bk4819, 0);
    return true;
}

bool radio_freqCounterRead(freq_t *freq)
{
    uint32_t hz;

    if (!bk4819_get_scan_freq(&c62_bk4819, &hz))
        return false;
    *freq = hz;
    return true;
}

void radio_freqCounterStop(void)
{
    bk4819_disable_freq_scan(&c62_bk4819);
}

/*
 * The PA keyed in bursts (DMR through a repeater, Settings "TS gate"):
 * its enable pin, a BK4819 GPIO, goes low between them, and the BK4819's
 * own PA output (REG_36) is cut. Measured on the air: the APC duty ramps
 * in 5-7 ms, the pin rises in 3 ms but falls in about 10, and both left
 * the other slot 12-15 dB down only. REG_36 acts at once, so it makes
 * the edges: the pin goes up GATE_PIN_LEAD_US before the window and
 * REG_36 at its start, both go down at its end. A thread of its own
 * sleeps from one edge to the next, on the transmit stream's clock: when
 * the codec handed each half to the DSP (the delay from there to the
 * air is in the caller's first). The BK4819 bus is locked (hwconfig.c),
 * and gateMtx keeps the end of the gating and an edge apart: a stopped
 * gate never switches the PA on again behind radio_disableRtx(), and
 * always gives REG_36 back.
 */
#define GATE_PIN_LEAD_US 4000
/*
 * REG_36 in TX, as BK4819 init writes it. Written again at each TX start
 * and at the end of the gating, not read back: a value of 0 left by the
 * gate would otherwise have stayed, every mode keyed without power.
 */
#define C62_REG36_TX 0xdfbfu
static K_MUTEX_DEFINE(gateMtx);
static bool gateActive;
static uint32_t gateFirst;   /* stream samples, see radio_txGate() */
static uint32_t gateLen;
static uint32_t gatePeriod;
static uint32_t gateRate;
static uint8_t gatePin;      /* GPIO_VHF_TX_PA or GPIO_UHF_TX_PA */
static bool gatePinOn = true; /* the PA pin as the gate left it */
static bool gateRfOn = true;  /* REG_36 as the gate left it */
static uint16_t gateReg36;   /* REG_36 in TX, read when the gate starts */
static K_SEM_DEFINE(gateSem, 0, 1);
static K_THREAD_STACK_DEFINE(gateStack, 1024);
static struct k_thread gateThread;
static bool gateStarted;

static int64_t gateNowUs(void)
{
    return (int64_t) k_ticks_to_us_floor64(k_uptime_ticks());
}

static void gateSetRf(bool on)
{
    if (on != gateRfOn) {
        BK4819_writeReg(&c62_bk4819, BK4819_REG_36, on ? gateReg36 : 0);
        gateRfOn = on;
    }
}

static void gateSetPin(bool on)
{
    if (on != gatePinOn) {
        if (on)
            gpioDev_set(&c62_bk4819_gpio, gatePin);
        else
            gpioDev_clear(&c62_bk4819_gpio, gatePin);
        gatePinOn = on;
    }
}

static void gateMain(void *a, void *b, void *c)
{
    (void) a;
    (void) b;
    (void) c;
    for (;;) {
        k_timeout_t wait = K_FOREVER;
        uint32_t clkSamples;
        int64_t clkUs;

        k_mutex_lock(&gateMtx, K_FOREVER);
        if (gateActive && csk6codec_rtxClock(&clkSamples, &clkUs)) {
            /* A window start: stream sample first, on the codec's clock */
            int64_t rate = gateRate;
            int64_t start = clkUs + ((int64_t) gateFirst
                                     - (int64_t) clkSamples) * 1000000 / rate;
            int64_t lenUs = (int64_t) gateLen * 1000000 / rate;
            int64_t perUs = (int64_t) gatePeriod * 1000000 / rate;
            int64_t lead = GATE_PIN_LEAD_US;
            int64_t now = gateNowUs();
            int64_t rel = (now - start) % perUs;

            if (lead > perUs - lenUs)
                lead = perUs - lenUs;
            if (rel < 0)
                rel += perUs;
            bool rf = rel < lenUs;
            bool pin = rf || rel >= perUs - lead;

            /* Down: the RF first; up: the pin first */
            if (!rf)
                gateSetRf(false);
            gateSetPin(pin);
            if (rf)
                gateSetRf(true);

            int64_t next;
            if (rf)
                next = lenUs - rel;
            else if (rel < perUs - lead)
                next = perUs - lead - rel;
            else
                next = perUs - rel;
            wait = K_TIMEOUT_ABS_US(now + next);
        } else if (gateActive) {
            /* No half handed over yet: look again soon, the PA on */
            wait = K_MSEC(2);
        }
        k_mutex_unlock(&gateMtx);
        /* Woken early by a new timing or the end */
        k_sem_take(&gateSem, wait);
    }
}

static void gateStop(void)
{
    k_mutex_lock(&gateMtx, K_FOREVER);
    if (gateActive && radioStatus == TX)
        gateSetPin(true);
    /* Whatever the gate left: the PA output back */
    BK4819_writeReg(&c62_bk4819, BK4819_REG_36, C62_REG36_TX);
    gateActive = false;
    gatePinOn = true;
    gateRfOn = true;
    k_mutex_unlock(&gateMtx);
    if (gateStarted)
        k_sem_give(&gateSem);
}

extern "C" void radio_txGate(uint32_t first, uint32_t len, uint32_t period,
                             uint32_t rate)
{
    if (period == 0 || len >= period || rate == 0 || radioStatus != TX) {
        gateStop();
        return;
    }
    if (!gateStarted) {
        k_thread_create(&gateThread, gateStack,
                        K_THREAD_STACK_SIZEOF(gateStack), gateMain, NULL,
                        NULL, NULL, K_PRIO_COOP(1), 0, K_NO_WAIT);
        k_thread_name_set(&gateThread, "tx_gate");
        gateStarted = true;
    }

    k_mutex_lock(&gateMtx, K_FOREVER);
    gateFirst = first;
    gateLen = len;
    gatePeriod = period;
    gateRate = rate;
    if (!gateActive) {
        gatePin = (config->txFrequency < 174000000) ? GPIO_VHF_TX_PA
                                                    : GPIO_UHF_TX_PA;
        gateReg36 = C62_REG36_TX;
        gatePinOn = true;
        gateRfOn = true;
    }
    gateActive = true;
    k_mutex_unlock(&gateMtx);
    k_sem_give(&gateSem);
}

/*
 * FM tone burst (repeater opening, 1750 Hz by default). The BK4819
 * tone generator 1 is summed into the TX modulation, as the Quansheng
 * firmware does for its 1750 Hz key: REG_70 enables it with its gain,
 * REG_71 = f x 10.32444 (26 MHz crystal, the factor the CTCSS word
 * uses x2). The microphone ADC is off meanwhile, so only the tone is
 * sent. REG_30 is changed in place: a full reset would retune the VCO
 * and drop the carrier at the repeater.
 */
#define C62_TONE_BURST_GAIN 66u

static void applyToneBurst(bool on, uint16_t hz)
{
    uint16_t reg30 = BK4819_readReg(&c62_bk4819, BK4819_REG_30);

    if (on) {
        uint32_t word = ((uint32_t) hz * 103244u + 5000u) / 10000u;

        BK4819_writeReg(&c62_bk4819, BK4819_REG_71, (uint16_t) word);
        BK4819_writeReg(&c62_bk4819, BK4819_REG_70,
                        BK4819_REG_70_ENABLE_TONE1 |
                        (C62_TONE_BURST_GAIN
                         << BK4819_REG_70_SHIFT_TONE1_TUNING_GAIN));
        BK4819_writeReg(&c62_bk4819, BK4819_REG_30,
                        reg30 & ~BK4819_REG30_MIC_ADC_ENABLE);
    } else {
        BK4819_writeReg(&c62_bk4819, BK4819_REG_70, 0);
        BK4819_writeReg(&c62_bk4819, BK4819_REG_30,
                        reg30 | BK4819_REG30_MIC_ADC_ENABLE);
    }
    toneBurstOn = on;
}

static bool toneBurstMode(void)
{
    return radioMode == OPMODE_FM;
}

void radio_enableTx()
{
    if (config->txDisable == 1)
        return;
    /*
     * RX-only modes and out-of-band TX: leave before any PA or TX LED
     * GPIO is touched so a refused PTT keeps the receiver running.
     */
    if (!freq_mode_tx_allowed((uint8_t)radioMode) ||
        !freq_tx_permitted(config->txFrequency, envelopeMode(radioMode)))
        return;

    /*
     * Already transmitting on this frequency in FM: only the tone
     * burst changed (PTT + MONI). Switch the tone, keep the carrier.
     */
    if (radioStatus == TX && toneBurstMode() &&
        txTuning() == lastTxFrequency) {
        bool want = config->toneEn;

        if (want != toneBurstOn)
            applyToneBurst(want, config->toneHz);
        return;
    }
#ifndef CONFIG_MBE
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
    /* Voice frames need the optional vocoder. */
    if (dvMode(radioMode))
        return;
#endif
#endif

    gpioDev_clear(&c62_bk4819_gpio, GPIO_VHF_RX_LNA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_UHF_RX_LNA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_VHF_TX_PA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_UHF_TX_PA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_ALC_TX_LED);

    //Before enable TX path delay to allow hardware to settle
    delayMs(5);

    /* With the TX frequency correction (Settings > Radio) */
    bk4819_set_freq(&c62_bk4819, txTuning());

    if (flatMode(radioMode))
        applyM17Fields(true);
    else {
        /* FM: the receiver may have been on a channel of another width */
        bk4819_SetFilterBandwidth(&c62_bk4819, config->bandwidth);
        setFmWidth();
        if (config->txToneEn && config->txDcs)
            bk4819_enable_cdcss(&c62_bk4819, dcsWord(config->txTone));
        else if (config->txToneEn)
            bk4819_enable_tx_ctcss(&c62_bk4819, config->txTone);
    }

    if (config->txFrequency < 174000000) {
        gpioDev_set(&c62_bk4819_gpio, GPIO_VHF_TX_PA);
    } else {
        gpioDev_set(&c62_bk4819_gpio, GPIO_UHF_TX_PA);
    }

    gpioDev_set(&c62_bk4819_gpio, GPIO_ALC_TX_LED);

    // depending on power level set PWM duty cycle for APC voltage control
    set_tx_power(c62_apcDuty(config->txPower));
    BK4819_writeReg(&c62_bk4819, BK4819_REG_36, C62_REG36_TX);

    bk4819_tx_on(&c62_bk4819);
    radioStatus = TX;
    lastTxFrequency = txTuning();
    toneBurstOn = false;
    if (toneBurstMode() && config->toneEn)
        applyToneBurst(true, config->toneHz);
}

void radio_disableRtx()
{
    gateStop();
    if (toneBurstOn)
        BK4819_writeReg(&c62_bk4819, BK4819_REG_70, 0);
    toneBurstOn = false;
    bk4819_disable_ctdcss(&c62_bk4819);

    gpioDev_clear(&c62_bk4819_gpio, GPIO_VHF_RX_LNA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_UHF_RX_LNA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_VHF_TX_PA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_UHF_TX_PA);
    gpioDev_clear(&c62_bk4819_gpio, GPIO_ALC_TX_LED);

    bk4819_rtx_off(&c62_bk4819);
    radioStatus = OFF;
}

void radio_updateConfiguration()
{
    /*
     * Update VCO frequency and tuning parameters if current operating status
     * is different from OFF.
     * This is done by calling again the corresponding functions, which is safe
     * to do and avoids code duplication.
     */
    if (radioStatus == RX)
        radio_enableRx();
    if (radioStatus == TX)
        radio_enableTx();
}

rssi_t radio_getRssi()
{
#ifdef C62_REG43_SWEEP
    /* Called by the rtx thread in RX, so it can own the BK4819 here */
    if (flatMode(radioMode) && radioStatus == RX) {
        int64_t now = k_uptime_get();
        bool recording = true;
#ifdef C62_BASEBAND_DUMP
        recording = baseband_dump_recording();
#endif
        if (reg43SweepStarted && recording)
            reg43SweepElapsed += now - reg43SweepLast;
        reg43SweepLast = now;
        if (!reg43SweepStarted || reg43SweepElapsed >= C62_REG43_SWEEP_MS) {
            if (reg43SweepStarted)
                reg43SweepIndex = (reg43SweepIndex + 1)
                                % ARRAY_SIZE(reg43Sweep);
            reg43SweepStarted = true;
            reg43SweepElapsed = 0;
            c62_rx_reg43 = reg43Sweep[reg43SweepIndex];
            BK4819_writeReg(&c62_bk4819, BK4819_REG_43, c62_rx_reg43);
        }
    }
#endif
#ifdef C62_AM_DIAG
    /* Called by the rtx thread in RX: log the AM AGC and codec level. */
    if (radioMode == OPMODE_AM && radioStatus == RX) {
        static int64_t last;
        int64_t now = k_uptime_get();

        if (now - last >= 250) {
            uint16_t r7e = BK4819_readReg(&c62_bk4819, BK4819_REG_7E);
            int idx = (r7e >> 12) & 7;
            int peak, clips;

            last = now;
            if (idx >= 4)
                idx -= 8;
            csk6_am_diag_take(&peak, &clips);
            printk("am: rssi %d cut %d agc idx %d sig %u peak %d clip %d\n",
                   bk4819_get_rssi(&c62_bk4819), bk4819_am_fix_cut_db(), idx,
                   (unsigned)((r7e >> 5) & 0x7f), peak, clips);
        }
    }
#endif
    /*
     * AM: the RSSI is read after the gain the AGC removed. Add it back,
     * so the squelch, S-meter and scan see the antenna level.
     */
    if (radioMode == OPMODE_AM && radioStatus == RX)
        return bk4819_get_rssi(&c62_bk4819) + bk4819_am_fix_cut_db();
    return bk4819_get_rssi(&c62_bk4819);
}

/*
 * AM gain loop, from the analog mode every 30 ms in AM receive, in the rtx
 * thread like radio_getRssi(). The step is measured, so a late call does
 * not slow the hold down.
 */
void radio_amAgcTick(void)
{
    static int64_t last;
    int64_t now = k_uptime_get();
    int64_t elapsed = now - last;

    last = now;
    if (radioMode != OPMODE_AM || radioStatus != RX)
        return;
    if (elapsed < 0 || elapsed > 1000)
        elapsed = 30;
    bk4819_am_fix_tick(&c62_bk4819, (uint16_t) elapsed);
}

enum opstatus radio_getStatus()
{
    return radioStatus;
}

extern "C" void c62_setRxOffset(int32_t hz)
{
    rxOffset = hz;
    if (radioStatus == RX && config != NULL)
        bk4819_set_freq(&c62_bk4819, config->rxFrequency + hz);
}

extern "C" int32_t c62_getRxOffset(void)
{
    return rxOffset;
}

#ifdef CONFIG_TETRA_AFC
void radio_setRxOffset(int32_t hz)
{
    c62_setRxOffset(hz);
}
#endif
