/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "interfaces/radio.h"
#include "interfaces/platform.h"
#include "hwconfig.h"
#include <string.h>
#include "core/close_call.h"
#include "core/spectrum.h"
#include "interfaces/delays.h"
#include "rtx/rtx.h"
#include "rtx/OpMode_FM.hpp"
#include "rtx/OpMode_M17.hpp"
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
#include "rtx/dv_io.h"
#endif
#if defined(CONFIG_TETRA) && !defined(PLATFORM_LINUX)
#include "rtx/OpMode_TETRA.hpp"
#endif
#ifdef CONFIG_DSTAR
#include "rtx/OpMode_DSTAR.hpp"
#endif
#ifdef CONFIG_NXDN
#include "rtx/OpMode_NXDN.hpp"
#endif
#ifdef CONFIG_DPMR
#include "rtx/OpMode_DPMR.hpp"
#endif
#ifdef CONFIG_YSF
#include "rtx/OpMode_YSF.hpp"
#endif
#ifdef CONFIG_DMR
#include "rtx/OpMode_DMR.hpp"
#endif
#ifdef CONFIG_P25_RX
#include "rtx/OpMode_P25.hpp"
#endif
#ifdef CONFIG_DVAUTO
#include "rtx/OpMode_AUTO.hpp"
#endif
#ifdef CONFIG_APPS
#include "rtx/OpMode_APP.hpp"
#endif

static pthread_mutex_t *cfgMutex; // Mutex for incoming config messages
static const rtxStatus_t *newCnf; // Pointer for incoming config messages
static bool gatePending;          // rtx_setTxGate() not applied yet
static rtxStatus_t lastCnf;       // The last configuration posted
static bool cnfOverridden;        // The RTX changed it since (spectrum)
static bool gateTxDisable;
static bool gatePttDisable;
static rtxStatus_t rtxStatus;     // RTX driver status
static rssi_t rssi;               // Current RSSI in dBm
static bool reinitFilter;         // Flag for RSSI filter re-initialisation

/* Raw RSSI readings since the last configuration (dual watch). */
static rssi_t    freshRssi[RTX_FRESH_RSSI_MAX];
static volatile uint8_t   freshN;
static volatile long long freshSince;
static bool      freshSkip;

static OpMode  *currMode;               // Pointer to currently active opMode handler
static bool     spectrumScanning;       // FM squelch reset while sweeping
static OpMode     noMode;               // Empty opMode handler for opmode::NONE
static OpMode_FM  fmMode;               // FM mode handler
static OpMode_FM amMode(OPMODE_AM);     // AM mode handler, RX only
static OpMode_FM usbMode(OPMODE_USB);   // USB, RX only
static OpMode_FM lsbMode(OPMODE_LSB);   // LSB, RX only

static bool spectrumAnalog(enum opmode id)
{
    return id == OPMODE_FM || id == OPMODE_AM ||
           id == OPMODE_USB || id == OPMODE_LSB;
}

extern "C" __attribute__((weak)) void radio_amAgcTick(void)
{
}
#ifdef CONFIG_M17
static OpMode_M17 m17Mode;        // M17 mode handler
#endif
#if defined(CONFIG_TETRA) && !defined(PLATFORM_LINUX)
static OpMode_TETRA tetraMode;          // TETRA mode handler
#endif
#ifdef CONFIG_DSTAR
static OpMode_DSTAR dstarMode;
#endif
#ifdef CONFIG_NXDN
static OpMode_NXDN nxdnMode;
#endif
#ifdef CONFIG_DPMR
static OpMode_DPMR dpmrMode;
#endif
#ifdef CONFIG_YSF
static OpMode_YSF ysfMode;
#endif
#ifdef CONFIG_DMR
static OpMode_DMR dmrMode;
#endif
#ifdef CONFIG_P25_RX
static OpMode_P25 p25Mode;
#endif
#ifdef CONFIG_DVAUTO
static OpMode_AUTO autoMode;
#endif
#if defined(CONFIG_DVAUTO) && defined(CONFIG_DMR_RX)
#include "rtx/dv_auto.h"
#include "protocols/DMR/DmrStatus.h"
#include "interfaces/delays.h"
/*
 * Auto mode finds DMR with dv_link's 8 kHz receiver, which tells the
 * mode but decodes DMR voice badly. Once it has found DMR, the DMR
 * mode's receiver takes over the frequency, every colour code, slot and
 * talkgroup heard, until the signal has been gone AUTO_DMR_QUIET_MS.
 */
#define AUTO_DMR_QUIET_MS 2000
static volatile bool autoDmr;
static long long autoDmrHeard;

static void autoDmrEnter()
{
    autoMode.disable();
    rtxStatus.opStatus = OFF;
    currMode = &dmrMode;
    dmrMode.enable();
    autoDmr = true;
    autoDmrHeard = getTick();
}

static void autoDmrLeave()
{
    autoDmr = false;
    dmrMode.disable();
    rtxStatus.opStatus = OFF;
    currMode = &autoMode;
    autoMode.enable();
}
#endif

#if defined(CONFIG_DVAUTO) && defined(CONFIG_M17)
#include "rtx/dv_auto.h"
#include "interfaces/delays.h"
/*
 * As for DMR: the 8 kHz C4FM receiver of the Auto mode only finds M17
 * (its stream sync, three frames in a row); the M17 mode's receiver
 * then takes the call, any destination and CAN, until it has been gone
 * AUTO_M17_QUIET_MS.
 */
#define AUTO_M17_QUIET_MS 1500
static volatile bool autoM17;
static long long autoM17Heard;

static void autoM17Enter()
{
    autoMode.disable();
    rtxStatus.opStatus = OFF;
    currMode = &m17Mode;
    m17Mode.enable();
    autoM17 = true;
    autoM17Heard = getTick();
}

/*
 * Module letter of an M17 reflector name ("M17-XXX C", "XLX123 C") or
 * of a lone letter, as the UI reads it; 0 when there is none.
 */
static char autoM17Module(const char *text)
{
    size_t n;
    char c;

    while(*text == ' ')
        text++;
    n = strnlen(text, 10);
    while(n > 0 && text[n - 1] == ' ')
        n--;
    if(n == 0 || strncmp(text, "ALL", n) == 0)
        return 0;
    c = text[n - 1];
    if(c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if(c < 'A' || c > 'Z')
        return 0;
    if(n == 1 || text[n - 2] == ' ' || text[n - 2] == '-')
        return c;
    return 0;
}

static void autoM17Leave()
{
    autoM17 = false;
    m17Mode.disable();
    rtxStatus.opStatus = OFF;
    rtxStatus.lsfOk = false;
    currMode = &autoMode;
    autoMode.enable();
}
#endif

#if defined(CONFIG_DVAUTO) && defined(CONFIG_P25_RX) && defined(CONFIG_YSF)
#include "protocols/P25/P25Status.h"
/*
 * As for DMR and M17: the Auto mode only finds P25 (dv_link.c, its
 * frame sync and network ID, twice); the P25 mode's receiver then takes
 * the call, any NAC, without following a trunked system away from the
 * frequency, until it has been gone AUTO_P25_QUIET_MS.
 */
#include "rtx/dv_auto.h"
#define AUTO_P25
#define AUTO_P25_QUIET_MS 2000
static volatile bool autoP25;
static long long autoP25Heard;

static void autoP25Enter()
{
    autoMode.disable();
    rtxStatus.opStatus = OFF;
    currMode = &p25Mode;
    p25Mode.enable();
    autoP25 = true;
    autoP25Heard = getTick();
}

static void autoP25Leave()
{
    autoP25 = false;
    p25Mode.disable();
    rtxStatus.opStatus = OFF;
    currMode = &autoMode;
    autoMode.enable();
}
#endif

bool rtx_autoP25()
{
#ifdef AUTO_P25
    return autoP25;
#else
    return false;
#endif
}

bool rtx_autoM17()
{
#if defined(CONFIG_DVAUTO) && defined(CONFIG_M17)
    return autoM17;
#else
    return false;
#endif
}

bool rtx_autoDmr()
{
#if defined(CONFIG_DVAUTO) && defined(CONFIG_DMR_RX)
    return autoDmr;
#else
    return false;
#endif
}
#ifdef CONFIG_APPS
static OpMode_APP appMode;
#endif

void rtx_init(pthread_mutex_t *m)
{
    // Initialise mutex for configuration access
    cfgMutex = m;
    newCnf = NULL;

    /*
     * Default initialisation for rtx status
     */
    rtxStatus.opMode = OPMODE_NONE;
    rtxStatus.bandwidth = BW_25;
    rtxStatus.txDisable = 0;
    rtxStatus.opStatus = OFF;
    rtxStatus.rxFrequency = 430000000;
    rtxStatus.txFrequency = 430000000;
    rtxStatus.txPower = 0.0f;
    rtxStatus.sqlLevel = 1;
    rtxStatus.rxToneEn = 0;
    rtxStatus.rxTone = 0;
    rtxStatus.txToneEn = 0;
    rtxStatus.txTone = 0;
    rtxStatus.invertRxPhase = false;
    rtxStatus.lsfOk         = false;
    rtxStatus.M17_src[0]    = '\0';
    rtxStatus.M17_dst[0]    = '\0';
    rtxStatus.M17_can_rx    = 0;
    rtxStatus.M17_clear     = false;
    rtxStatus.M17_link[0]   = '\0';
    rtxStatus.M17_refl[0]   = '\0';
    rtxStatus.M17_meta_text[0] = '\0';
    currMode = &noMode;

    /*
     * Initialise low-level platform-specific driver
     */
    radio_init(&rtxStatus);
    radio_updateConfiguration();

    /*
     * Initial value for RSSI filter
     */
    rssi = radio_getRssi();
    reinitFilter = false;
}

void rtx_terminate()
{
    rtxStatus.opStatus = OFF;
    rtxStatus.opMode = OPMODE_NONE;
    currMode->disable();
    radio_terminate();
}

void rtx_setTxGate(bool txDisable, bool pttDisable)
{
    pthread_mutex_lock(cfgMutex);
    gateTxDisable  = txDisable;
    gatePttDisable = pttDisable;
    gatePending    = true;
    pthread_mutex_unlock(cfgMutex);
}

void rtx_configure(const rtxStatus_t *cfg)
{
    /*
     * NOTE: an incoming configuration may overwrite a preceding one not yet
     * read by the radio task. This mechanism ensures that the radio driver
     * always gets the most recent configuration.
     */

    pthread_mutex_lock(cfgMutex);
    newCnf = cfg;
    pthread_mutex_unlock(cfgMutex);
}

const rtxStatus_t *rtx_getStatus()
{
    return &rtxStatus;
}

/*
 * A digital call goes on after PTT release until its end frames are sent.
 * On release dual watch (focus on the side not received) and Auto post
 * the receive configuration at once: a change of mode unkeyed the radio in
 * the middle of a voice frame, no end frame went out and OpenWebRX played
 * noise for a second (C4FM, recorded on the air on 2026-12-22). The
 * configuration waits until the transmitter is off.
 */
static bool txEnding()
{
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
    return dv_io_ending();
#else
    return false;
#endif
}

bool rtx_transmitting()
{
    return rtxStatus.opStatus == TX;
}

void rtx_task()
{
    // Check if there is a pending new configuration and, in case, read it.
    bool reconfigure = false;
    bool newChannel = false;
    if(pthread_mutex_trylock(cfgMutex) == 0)
    {
        if((newCnf != NULL) && !txEnding())
        {
            // Copy new configuration and override opStatus flags
            uint8_t tmp = rtxStatus.opStatus;
            memcpy(&rtxStatus, newCnf, sizeof(rtxStatus_t));
            memcpy(&lastCnf, newCnf, sizeof(rtxStatus_t));
            rtxStatus.opStatus = tmp;

            reconfigure = true;
            newChannel = true;
            newCnf = NULL;
            cnfOverridden = false;
            /* The configuration carries its own TX lockout. */
            gatePending = false;
        }
        else if(gatePending)
        {
            /*
             * A spectrum sweep (the spectrum screen, a roaming probe, a
             * memory scan batch) put the receiver in FM: once it is over,
             * the channel's configuration comes back whole. Else a
             * digital channel was left in FM, its squelch
             * opening on the signal.
             */
            if(cnfOverridden && !spectrum_is_active())
            {
                uint8_t tmp = rtxStatus.opStatus;

                memcpy(&rtxStatus, &lastCnf, sizeof(rtxStatus_t));
                rtxStatus.opStatus = tmp;
                reconfigure = true;
                newChannel = true;
                cnfOverridden = false;
            }
            rtxStatus.txDisable  = gateTxDisable ? 1 : 0;
            rtxStatus.pttDisable = (gatePttDisable || gateTxDisable) ? 1 : 0;
            gatePending = false;
        }

        pthread_mutex_unlock(cfgMutex);
    }

    /*
     * A spectrum sweep must stay in FM with TX disabled. The UI may have
     * posted the channel mode (M17, TETRA) when leaving the VFO. Listening
     * (HOLD) uses the mode of the channel the spectrum came from: AM, USB,
     * LSB or FM.
     */
    if(spectrum_is_active())
    {
        /* Its search writes the filter and the frequency too. */
        if(close_call_is_active())
            cnfOverridden = true;

        uint8_t want = spectrum_rx_mode();
        uint8_t have = currMode->getID();

        /* Auto hands a DMR or M17 call to that mode: still Auto. */
        if(want == OPMODE_AUTO &&
           (rtx_autoDmr() || rtx_autoM17() || rtx_autoP25()))
            have = OPMODE_AUTO;

        if(rtxStatus.opMode != want || have != want ||
           rtxStatus.txDisable == 0 ||
           rtxStatus.rxToneEn || rtxStatus.txToneEn || rtxStatus.toneEn)
        {
            rtxStatus.opMode = want;
            rtxStatus.txDisable = 1;
            rtxStatus.rxToneEn = 0;
            rtxStatus.txToneEn = 0;
            rtxStatus.toneEn = false;
            reconfigure = true;
            cnfOverridden = true;
        }
    }

#if defined(CONFIG_DVAUTO) && defined(CONFIG_DMR_RX)
    /*
     * A new configuration ends the hand-over: back to Auto if it is
     * still Auto (a new frequency is a new signal), else the switch below
     * leaves the DMR receiver for the mode asked (or keeps it for DMR).
     */
    if(reconfigure && autoDmr)
    {
        if(rtxStatus.opMode == OPMODE_AUTO)
            autoDmrLeave();
        else
            autoDmr = false;
    }
#endif

#if defined(CONFIG_DVAUTO) && defined(CONFIG_M17)
    /* As for DMR, a new configuration ends the hand-over. */
    if(reconfigure && autoM17)
    {
        if(rtxStatus.opMode == OPMODE_AUTO)
            autoM17Leave();
        else
            autoM17 = false;
    }
#endif

#ifdef AUTO_P25
    /* As for DMR, a new configuration ends the hand-over. */
    if(reconfigure && autoP25)
    {
        if(rtxStatus.opMode == OPMODE_AUTO)
            autoP25Leave();
        else
            autoP25 = false;
    }
#endif

    /* The frequency counter goes before the receiver is used again. */
    if(reconfigure || !close_call_is_searching())
        close_call_release();

    if(reconfigure)
    {
        // Hard lockout implies PTT gate: enforce consistency in the RTX thread.
        if (rtxStatus.txDisable)
            rtxStatus.pttDisable = 1;

        // Force TX and RX tone squelch to off for OpModes different from FM.
        if (rtxStatus.opMode != OPMODE_FM) {
            rtxStatus.txToneEn = 0;
            rtxStatus.rxToneEn = 0;
        }

        /*
         * Handle change of opMode:
         * - deactivate current opMode and switch operating status to "OFF";
         * - update pointer to current mode handler to the OpMode object for the
         *   selected mode;
         * - enable the new mode handler
         */
        if (currMode->getID() != rtxStatus.opMode) {
            // Forward opMode change also to radio driver
            radio_setOpmode(static_cast<enum opmode>(rtxStatus.opMode));

            currMode->disable();
            rtxStatus.opStatus = OFF;

            switch(rtxStatus.opMode)
            {
                case OPMODE_NONE: currMode = &noMode;  break;
                case OPMODE_FM:   currMode = &fmMode;  break;
                case OPMODE_AM:
                    currMode = &amMode;
                    break;
                case OPMODE_USB:
                    currMode = &usbMode;
                    break;
                case OPMODE_LSB:
                    currMode = &lsbMode;
                    break;
#ifdef CONFIG_M17
                case OPMODE_M17:  currMode = &m17Mode; break;
                #endif
                #ifdef CONFIG_TETRA
                case OPMODE_TETRA:
                    /*
                     * The Linux C62 emulator draws the TETRA screens without
                     * linking libtetra. An empty handler keeps the UI in that
                     * mode; the radio still runs OpMode_TETRA.
                     */
                    #ifdef PLATFORM_LINUX
                    currMode = &noMode;
                    #else
                    currMode = &tetraMode;
                    #endif
                    break;
                #endif
#ifdef CONFIG_DSTAR
                case OPMODE_DSTAR: currMode = &dstarMode; break;
#endif
#ifdef CONFIG_NXDN
                case OPMODE_NXDN:  currMode = &nxdnMode;  break;
#endif
#ifdef CONFIG_DPMR
                case OPMODE_DPMR:  currMode = &dpmrMode;  break;
#endif
#ifdef CONFIG_YSF
                case OPMODE_YSF:   currMode = &ysfMode;   break;
#endif
#ifdef CONFIG_DMR
                case OPMODE_DMR:   currMode = &dmrMode;   break;
#endif
#ifdef CONFIG_P25_RX
                case OPMODE_P25:   currMode = &p25Mode;   break;
#endif
#ifdef CONFIG_DVAUTO
                case OPMODE_AUTO:  currMode = &autoMode;  break;
#endif
#ifdef CONFIG_APPS
                case OPMODE_APP:   currMode = &appMode;   break;
#endif
                default:   currMode = &noMode;
            }

            currMode->enable();
        }

        // Tell radio driver that there was a change in its configuration.
        radio_updateConfiguration();
        spectrum_rx_restarted(newChannel);
    }

    /*
     * While sweeping, do not run the FM handler: it sleeps 30 ms and opens
     * the speaker on every strong bin. One hop per call, then return.
     * Hold retunes the centre once and falls through so the squelch works.
     */
    if(spectrum_is_active())
    {
        if(!spectrum_is_hold())
        {
            if (!spectrumScanning &&
                spectrumAnalog(currMode->getID())) {
                currMode->disable();
                rtxStatus.opStatus = OFF;
                currMode->enable();
            }
            spectrumScanning = true;
            if (close_call_is_searching())
                close_call_hop(&rtxStatus);
            else
                spectrum_hop(&rtxStatus);
            return;
        }

        if(spectrumScanning)
        {
            if (spectrumAnalog(currMode->getID())) {
                currMode->disable();
                rtxStatus.opStatus = OFF;
                currMode->enable();
            }
            spectrumScanning = false;
        }
        /* Just tuned: the filter starts from this column's level. */
        if(spectrum_park(&rtxStatus))
            reinitFilter = true;

        /*
         * Held by the squelch bar: the end of the call (the level gone
         * under the bar for a while) gives the receiver back to the
         * sweep, on the next tick.
         */
        if(spectrum_hold_check(radio_getRssi(), getTick()))
            return;
    }
    else
    {
        spectrumScanning = false;
    }

    /*
     * RSSI update block, run only when radio is in RX mode.
     *
     * RSSI value is passed through a filter with a time constant of 60ms
     * (cut-off frequency of 15Hz) at an update rate of 33.3Hz.
     *
     * The low pass filter skips an update step if a new configuration has
     * just been applied. This is a workaround for the AT1846S returning a
     * full-scale RSSI value immediately after one of its parameters changed,
     * thus causing the squelch to open briefly.
     *
     * Also, the RSSI filter is re-initialised every time radio stage is
     * switched back from TX/OFF to RX. This provides a workaround for some
     * radios reporting a full-scale RSSI value when transmitting.
     */
    if (reconfigure) {
        /* New channel: the readings start again (first one skipped, the
         * receiver may still be settling on the new frequency) */
        freshN = 0;
        freshSkip = true;
        freshSince = getTick();
        /*
         * A new channel (dual watch, a memory, a VFO) starts the filter
         * from its own level: the next reading kept a quarter of the
         * other channel's level, and a strong DMR or digital
         * signal there opened the FM squelch here.
         */
        if (newChannel)
            reinitFilter = true;
    }
    if (rtxStatus.opStatus == RX) {
        if (!reconfigure) {
            rssi_t raw = radio_getRssi();

            if (freshSkip)
                freshSkip = false;
            else if (freshN < RTX_FRESH_RSSI_MAX) {
                freshRssi[freshN] = raw;
                freshN = freshN + 1;
            }
            if (!reinitFilter) {
                /*
                 * Filter RSSI value using 15.16 fixed point math. Equivalent
                 * floating point code is: rssi = 0.74*radio_getRssi() + 0.26*rssi
                 */
                int32_t filt_rssi = (raw * 0xBD70)
                                  + (rssi * 0x428F);
                rssi = (filt_rssi + 32768) >> 16; // Round to nearest
            } else {
                rssi = raw;
                reinitFilter = false;
            }
            spectrum_hold_sample(rssi);
        }
    } else {
        // Reinit required if current operating status is TX or OFF
        reinitFilter = true;
    }

    /*
     * Forward the periodic update step to the currently active opMode handler.
     * Call is placed after RSSI update to allow handler's code have a fresh
     * version of the RSSI level.
     */
#if defined(CONFIG_DVAUTO) && defined(CONFIG_DMR_RX)
    if((!spectrum_is_active() || spectrum_is_hold()) &&
       rtxStatus.opMode == OPMODE_AUTO)
    {
        if(!autoDmr && currMode == &autoMode && rtxStatus.opStatus == RX &&
           dv_link_auto_heard() == DV_HEARD_DMR)
            autoDmrEnter();
        else if(autoDmr)
        {
            struct dmrStatus ds;

            dmr_getStatus(&ds);
            if(ds.locked || ds.slot[0].active || ds.slot[1].active ||
               ds.slot[2].active)
                autoDmrHeard = getTick();
            else if(getTick() - autoDmrHeard > AUTO_DMR_QUIET_MS)
                autoDmrLeave();
        }
        /* Every colour code, talkgroup and slot: Auto is a monitor */
        if(autoDmr)
            rtxStatus.dmr_moni = 3;
    }
#endif

#if defined(CONFIG_DVAUTO) && defined(CONFIG_M17)
    if((!spectrum_is_active() || spectrum_is_hold()) &&
       rtxStatus.opMode == OPMODE_AUTO)
    {
        if(!autoM17 && currMode == &autoMode && rtxStatus.opStatus == RX &&
           dv_link_auto_heard() == DV_HEARD_M17)
            autoM17Enter();
        else if(autoM17)
        {
            if(rtxStatus.lsfOk || m17Mode.isLocked())
                autoM17Heard = getTick();
            if(rtxStatus.lsfOk)
            {
                char mod = autoM17Module(rtxStatus.M17_dst);

                if(mod == 0)
                    mod = autoM17Module(rtxStatus.M17_refl);
                dv_link_auto_m17_module(mod);
            }
            else if(getTick() - autoM17Heard > AUTO_M17_QUIET_MS)
                autoM17Leave();
        }
    }
#endif

#ifdef AUTO_P25
    if((!spectrum_is_active() || spectrum_is_hold()) &&
       rtxStatus.opMode == OPMODE_AUTO)
    {
        if(!autoP25 && currMode == &autoMode && rtxStatus.opStatus == RX &&
           dv_link_auto_heard() == DV_HEARD_P25)
            autoP25Enter();
        else if(autoP25)
        {
            struct p25Status ps;

            p25_getStatus(&ps);
            if(ps.locked || ps.current.active)
                autoP25Heard = getTick();
            else if(getTick() - autoP25Heard > AUTO_P25_QUIET_MS)
                autoP25Leave();
        }
    }
#endif

    currMode->update(&rtxStatus, reconfigure);

    /*
     * Charge indicator only while nothing else owns the LED.
     * RX and TX set it themselves just above; leave that choice.
     * It goes out once the battery is full or the charger is removed.
     */
    static bool chargeLed = false;
    bool charge = platform_isCharging() && !platform_isCharged();

    if (rtxStatus.opStatus == OFF && (charge || chargeLed)) {
        if (charge)
            platform_ledOn(GREEN);
        else
            platform_ledOff(GREEN);
        chargeLed = charge;
    }
}

rssi_t rtx_getRssi()
{
    return rssi;
}

uint8_t rtx_freshRssi(rssi_t *buf, uint8_t max, long long *since)
{
    uint8_t n = freshN;

    if (n > max)
        n = max;
    for (uint8_t i = 0; i < n; i++)
        buf[i] = freshRssi[i];
    *since = freshSince;
    return n;
}

bool rtx_rxSquelchOpen()
{
    /*
     * The state thread asks before the rtx thread has run rtx_init():
     * no mode yet, so no squelch open (calling through the null mode
     * faulted the C62 at boot).
     */
    if(currMode == nullptr)
        return false;

    return currMode->rxSquelchOpen();
}

int rtx_addPacketRx(struct pktDesc *packet)
{
    int ret;

    if (packet->status != PKT_STATUS_IDLE)
        return -EPERM;

    if ((packet->buffer == NULL) || (packet->size == 0))
        return -EINVAL;

    packet->status = PKT_STATUS_SUBMITTED;
    packet->res = 0;
    ret = currMode->addPacketRx(packet);
    if (ret)
        packet->status = PKT_STATUS_IDLE;

    return ret;
}

int rtx_addPacketTx(struct pktDesc *packet)
{
    int ret;

    if (packet->status != PKT_STATUS_IDLE)
        return -EPERM;

    if ((packet->buffer == NULL) || (packet->size == 0))
        return -EINVAL;

    packet->status = PKT_STATUS_SUBMITTED;
    packet->res = 0;
    ret = currMode->addPacketTx(packet);
    if (ret)
        packet->status = PKT_STATUS_IDLE;

    return ret;
}
