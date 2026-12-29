/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "interfaces/platform.h"
#include "interfaces/delays.h"
#include "interfaces/radio.h"
#include "rtx/OpMode_FM.hpp"
#include "rtx/rtx.h"
#include "core/freq_limits.h"
#include "core/utils.h"

#if defined(PLATFORM_TTWRPLUS)
#include "drivers/baseband/AT1846S.h"
#endif

/**
 * \internal
 * On MD-UV3x0 radios the volume knob does not regulate the amplitude of the
 * analog signal towards the audio amplifier but it rather serves to provide a
 * digital value to be fed into the HR_C6000 lineout DAC gain. We thus have to
 * provide the helper function below to keep the real volume level consistent
 * with the knob position.
 */
#if defined(PLATFORM_TTWRPLUS)
void _setVolume()
{
    static uint8_t oldVolume = 0xFF;
    uint8_t volume = platform_getVolumeLevel();

    if(volume == oldVolume)
        return;

    // AT1846S volume control is 4 bit
    AT1846S::instance().setRxAudioGain(volume / 16, volume / 16);
    oldVolume = volume;
}
#endif

/** DCS hold in ticks of 30 ms: a little more than one code word. */
static constexpr uint8_t DCS_HOLD_TICKS = 7;

OpMode_FM::OpMode_FM(enum opmode id)
    : rfSqlOpen(false)
    , sqlOpen(false)
    , enterRx(true)
    , modeId(id)
    , txDenied(false)
    , denyTicks(0)
    , dcsHold(0)
{
}

OpMode_FM::~OpMode_FM()
{
}

void OpMode_FM::enable()
{
    dcsHold = 0;
    // When starting, close squelch and prepare for entering in RX mode.
    rfSqlOpen = false;
    sqlOpen   = false;
    enterRx   = true;
    txDenied = false;
    denyTicks = 0;
}

void OpMode_FM::disable()
{
    // Clean shutdown.
    platform_ledOff(GREEN);
    platform_ledOff(RED);
    audioPath_release(rxAudioPath);
    audioPath_release(txAudioPath);
    radio_disableRtx();
    if (txDenied)
        platform_beepStop();
    rfSqlOpen = false;
    sqlOpen   = false;
    enterRx   = false;
    txDenied = false;
    denyTicks = 0;
}

void OpMode_FM::update(rtxStatus_t *const status, const bool newCfg)
{
    // A new channel or tone: no hold left from the one before
    if(newCfg)
        dcsHold = 0;

    #if defined(PLATFORM_TTWRPLUS)
    // Set output volume by changing the HR_C6000 DAC gain
    _setVolume();
    #endif

    // RX logic
    if(status->opStatus == RX)
    {
        // RF squelch mechanism: the squelch level is the S-level opening
        // it, S0 (open) to S9 + 20 dB, as on the S-meter
        rssi_t squelch = sLevelToRssi(status->sqlLevel);
        rssi_t rssi    = rtx_getRssi();

        // Provide a bit of hysteresis, only change state if the RSSI has
        // moved more than 1dBm on either side of the current squelch setting.
        if((rfSqlOpen == false) && (rssi > (squelch + 1))) rfSqlOpen = true;
        if((rfSqlOpen == true)  && (rssi < (squelch - 1))) rfSqlOpen = false;

        // Local flags for current RF and tone squelch status
        bool rfSql   = ((status->rxToneEn == 0) && (rfSqlOpen == true));
        bool toneSql = ((status->rxToneEn == 1) && radio_checkRxDigitalSquelch());

        /*
         * DCS: a bit lost on a weak signal drops the code until the next
         * whole word (170 ms). Keep an open squelch that long as long as
         * the carrier is there.
         */
        if(toneSql && status->rxDcs)
            dcsHold = DCS_HOLD_TICKS;
        else if((dcsHold > 0) && status->rxDcs && status->rxToneEn &&
                rfSqlOpen)
        {
            dcsHold--;
            toneSql = true;
        }
        else
            dcsHold = 0;

        // Audio control
        if((sqlOpen == false) && (rfSql || toneSql))
        {
            rxAudioPath = audioPath_request(SOURCE_RTX, SINK_SPK, PRIO_RX);
            if(rxAudioPath > 0) sqlOpen = true;
        }

        if((sqlOpen == true) && (rfSql == false) && (toneSql == false))
        {
            audioPath_release(rxAudioPath);
            sqlOpen = false;
        }
    }
    else if((status->opStatus == OFF) && enterRx)
    {
        radio_disableRtx();

        radio_enableRx();
        status->opStatus = RX;
        enterRx = false;
    }

    // TX logic
    if(platform_getPttStatus() && (status->opStatus != TX) &&
                                  (status->pttDisable == 0))
    {
        bool rx_only = modeId == OPMODE_AM || modeId == OPMODE_USB ||
                       modeId == OPMODE_LSB;
        bool allowed = freq_mode_tx_allowed((uint8_t)modeId);
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
        if (allowed)
            allowed = freq_tx_permitted(status->txFrequency, rx_only);
#else
        if (allowed && rx_only)
            allowed = false;
#endif
        if (!allowed) {
            if (!txDenied) {
                platform_beepStart(400);
                txDenied = true;
                denyTicks = 0;
            }
        } else {
            txDenied = false;
            audioPath_release(rxAudioPath);
            radio_disableRtx();

            txAudioPath = audioPath_request(SOURCE_MIC, SINK_RTX, PRIO_TX);
            radio_enableTx();

            status->opStatus = TX;
        }
    }

    if (txDenied) {
        denyTicks++;
        if (denyTicks == 5)
            platform_beepStop();
    }

    if (!platform_getPttStatus() && txDenied) {
        platform_beepStop();
        txDenied = false;
        denyTicks = 0;
    }

    if(!platform_getPttStatus() && (status->opStatus == TX))
    {
        audioPath_release(txAudioPath);
        radio_disableRtx();

        status->opStatus = OFF;
        enterRx = true;
        sqlOpen = false;  // Force squelch to be redetected.
    }

    // Led control logic
    switch(status->opStatus)
    {
        case RX:
            if(radio_checkRxDigitalSquelch())
            {
                platform_ledOn(GREEN);  // Red + green LEDs ("orange"): tone squelch open
                platform_ledOn(RED);
            }
            else if(rfSqlOpen)
            {
                platform_ledOn(GREEN);  // Green LED only: RF squelch open
                platform_ledOff(RED);
            }
            else
            {
                platform_ledOff(GREEN);
                platform_ledOff(RED);
            }

            break;

        case TX:
            platform_ledOff(GREEN);
            platform_ledOn(RED);
            break;

        default:
            platform_ledOff(GREEN);
            platform_ledOff(RED);
            break;
    }

    if (modeId == OPMODE_AM && status->opStatus == RX)
        radio_amAgcTick();

    // Sleep thread for 30ms for 33Hz update rate
    sleepFor(0u, 30u);
}

bool OpMode_FM::rxSquelchOpen()
{
    return sqlOpen;
}
