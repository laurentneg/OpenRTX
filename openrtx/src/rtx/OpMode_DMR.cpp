/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#ifdef __ZEPHYR__
#include <zephyr/kernel.h>
#endif
#include <string.h>
#include "interfaces/audio.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include "protocols/DMR/DmrLink.h"
#ifdef C62_BASEBAND_DUMP_TRIGGER
#include "drivers/audio/baseband_dump_c62.h"
#endif
#ifdef CONFIG_DMR_TX
#include "protocols/DMR/DmrMod.h"
#include "protocols/DMR/DmrTx.h"
#include "protocols/DMR/DmrTxVoice.h"
#include "protocols/M17/DSP.hpp"
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "core/state.h"
#ifdef PLATFORM_C62
#include "drivers/audio/csk6_codec.h"
#endif
#ifdef CONFIG_ROGER_BEEP
#include "core/roger_beep.h"
#endif
#ifdef CONFIG_VOX
#include "core/vox.h"
#endif
#endif
#include "protocols/DMR/DmrCrypt.h"
#include "protocols/DMR/DmrSpeech.h"
#include "protocols/DMR/DmrStatus.h"
#include "core/state.h"
#ifdef CONFIG_REPLAY
#include "core/replay.h"
#endif
#ifdef CONFIG_CHLIST
#include "core/chlist.h"
#endif
#include "rtx/OpMode_DMR.hpp"
#include "rtx/dv_io.h"
#include "rtx/dv_link.h"
#include "core/freq_limits.h"
#ifdef CONFIG_TETRA_LOG
#include "protocols/TETRA/TetraLog.h"
#endif

/* 30 ms per half buffer: one timeslot */
#define HALF_SAMPLES 1440

/* Samples dropped after starting: the receiver and audio path settle */
#define SETTLE_SAMPLES (DMR_DEMOD_IN_RATE / 10)

/* Signal summary in the log this often, ms */
#define LOG_SIGNAL_MS 10000

/*
 * The receive log is the TETRA one (same UART and history): DMR lines start
 * with "dmr".
 */
#ifdef CONFIG_TETRA_LOG
#define DLOG(...) tetraLog_printf(getTick(), __VA_ARGS__)
#else
#define DLOG(...) \
    do {          \
    } while (0)
#endif

/*
 * A call through a repeater: how it was timed, on the console in every
 * build (the TETRA log is not in all of them).
 */
#if defined(CONFIG_TETRA_LOG)
#define RLOG(...) DLOG(__VA_ARGS__)
#elif defined(__ZEPHYR__)
#define RLOG(fmt, ...) printk(fmt "\n", ##__VA_ARGS__)
#else
#define RLOG(...) DLOG(__VA_ARGS__)
#endif

/*
 * Large state: static, there is only one DMR mode. The sample buffer is
 * also NXDN's (OpMode_NXDN.cpp): one mode runs at a time, and RAM is short
 */
int16_t dmrBaseband[2 * HALF_SAMPLES];
#define baseband dmrBaseband
#ifdef CONFIG_DMR_SECTION
static struct dmrLink receiver __attribute__((section(CONFIG_DMR_SECTION)));
#else
static struct dmrLink receiver;
#endif
#ifdef CONFIG_DMR_TX
/*
 * Transmission (C62_DMR_TX): on PTT or VOX, a group call as a mobile in
 * simplex, to the talkgroup, from the ID and on the colour code of Settings
 * > DMR: the voice LC header three times, voice superframes while keyed and
 * until the speech said by then and the roger beep are sent, then the
 * terminator twice. The voice bursts carry the microphone's speech
 * (DmrTxVoice.h), or silence without C62_DMR_VOICE or while the encoder is
 * behind; the headers give it 180 ms to get ahead. A talk permit tone plays
 * in the speaker before a call keyed with PTT.
 * The carrier stays on for the whole call, on any frequency the radio tunes:
 * staying within your licence is up to you.
 */
#define TX_HEADERS 3
#define TX_TERMINATORS 2
/* Longest wait, once let go, for the rest of the speech and the roger beep */
#define TX_FINISH_MAX_MS 3000
/* Outer deviation 1944 Hz, as M17's 2400 Hz is reached (Modulator.cpp:
 * symbols times 23000 through its filter), scaled */
#define M17_RRC_GAIN 23000.0f
#define DMR_OVER_M17 (1944.0f / 2400.0f)

/* Shared with NXDN's transmitter (OpMode_NXDN.cpp): one mode at a time */
#ifdef CONFIG_DMR_SECTION
int16_t dmrTxBuffer[2 * DMR_MOD_PERIOD_SAMPLES]
    __attribute__((section(CONFIG_DMR_SECTION), aligned(4)));
#else
int16_t dmrTxBuffer[2 * DMR_MOD_PERIOD_SAMPLES];
#endif
#define txBuffer dmrTxBuffer
static struct dmrMod txMod;
static struct dmrTxCall txCall;
static unsigned txSeq;   /* Bursts sent in this call */
static unsigned txLeft;  /* Terminators still to send, once ending */
static bool txEnding;
static uint8_t txCc;     /* Colour code of this call */
static bool txFinishing; /* Let go: the rest of the speech going out */
static long long txFinishStart;
static bool txByPtt;     /* Keyed with PTT, not VOX */
static bool txEncrypted; /* Encrypted (Enhanced Privacy) */
static uint8_t txKey[DMR_CRYPT_KEY_BYTES];
static uint8_t txKeyId;
static uint32_t txMi;      /* This superframe's MI */
#ifdef CONFIG_VOX
static bool voxKeyed;      /* VOX has the transmitter keyed */
static bool voxMonitoring; /* The microphone is kept captured */
static bool voxWaitQuiet;  /* After VOX_MAX_MS: not again until quiet */
static long long voxLoud;  /* Last time the microphone was loud enough */
static long long voxStart; /* When VOX keyed up */
static long long voxBusy;  /* Last time a DMR signal was heard */
#endif
static long long txStart;
static long long txLast;   /* When the last burst was handed over */
static long long txGapMax; /* Longest between two, ms: 60 if on time */
#ifdef __ZEPHYR__
static int txPrio; /* The rtx thread's own priority, raised during a call */
static bool txPrioRaised;
#endif
static pathId txPath = -1;
static streamId txStream = -1;
static stream_sample_t *txIdle;
static void txEnd(void);
#endif

#ifdef __ZEPHYR__
/*
 * Receiving, the rtx thread is above the speech decoder too: they had the
 * same priority, no time slicing, and the decoder (about half the CPU, a
 * burst's three frames at a time) kept the receiver from its samples for
 * longer than its buffer holds. Samples were lost, the bursts' timing
 * jumped, two syncs in a row were missed and the lock went, on a strong
 * signal, with garbled frames (beeps) around it.
 */
static int rxPrio;
static bool rxPrioRaised;

/*
 * A call through a repeater or a duplex hotspot (TX and RX frequencies
 * differ) is timed on its downlink: an MMDVM in duplex puts a burst on
 * the slot it transmits when the burst arrives. The downlink last heard:
 */
static uint32_t dlBursts;    /* receiver.bsBursts seen */
static long long dlTick;     /* when heard */
/*
 * getTick() of a TS1 sync of the downlink, in 1/16 ms. A burst's time
 * is read when the rtx thread gets its block, late whenever the thread
 * was busy: the earliest reading is the right one, so a reading earlier
 * than this moves it at once, a later one only by 1/32 (clock drift).
 */
static long long dlPhase16;
static int dlLate16;         /* latest reading over this, the worst seen */
static uint8_t dlSlot;       /* its slot, 1 or 2 */
static freq_t dlFreq;
/* No downlink at PTT: wake the repeater, then listen for it */
static bool wakeTx;          /* the wake-up CSBKs are going out */
static bool listening;
static long long listenFrom;
/*
 * A PTT answers the call heard (DmrStatus reply hold): its timeslot,
 * colour code and talkgroup or caller replace the channel's for the
 * transmission, taken when the PTT goes down. The channel's are kept to
 * give back, as a new configuration from the UI brings them again.
 */
static bool replyLatched;      /* the PTT has been looked at */
static bool replyOn;           /* and it answers a call */
static uint8_t replyFlags;
static uint32_t replyTg;
static uint8_t chanFlags;      /* the channel's, given back */
static uint32_t chanTg;
static bool pttBlocked;        /* no repeater: until the PTT is released */
static uint32_t chanKey;       /* the channel received, to see it change */
#define DL_FRESH_MS 1500     /* a downlink heard this recently is up */
#define DL_LISTEN_MS 1200    /* longest wait for it after the wake-up */

/* Settings > Digital > DMR > Rpt timing: 0 is the default */
static int rptTimingMs(void)
{
    uint8_t v = state.dmr.rpt_timing;

    return (v == 0) ? DMR_RPT_TIMING_DEFAULT_MS : (int)(v - 1) * 5;
}

/* Settings > DMR > TS gate: 0 off, else 1 + the delay to the air, ms */
static int tsGate(void)
{
    uint8_t v = state.dmr.ts_gate;

    if (v < 1 || v > DMR_TS_GATE_MAX)
        return 0;
    return 1 + (int)(v - 1) * 2;
}
#endif

#ifdef CONFIG_TETRA_LOG
static long long lastSignalLog;
static uint32_t busyCycles;  /* Spent in the receiver since the last log */
static uint32_t busySamples; /* Samples it processed meanwhile */
#endif

static const char *syncName(enum dmrSync s)
{
    switch (s) {
        case DMR_SYNC_BS:
            return "base station";
        case DMR_SYNC_MS:
            return "mobile";
        case DMR_SYNC_TDMA1:
            return "direct TS1";
        case DMR_SYNC_TDMA2:
            return "direct TS2";
        default:
            return "none";
    }
}

/** Log line for a call event */
static void logCall(const struct dmrEvent *ev)
{
#ifdef CONFIG_TETRA_LOG
    const struct dmrCall *c = &ev->u.call.call;
    char slot[8], ids[48] = "";

    if (c->slot != 0)
        snprintf(slot, sizeof(slot), "TS%u", c->slot);
    else
        snprintf(slot, sizeof(slot), "simplex");
    if (c->ids)
        snprintf(ids, sizeof(ids), " %s %lu from %lu", c->group ? "TG" : "to",
                 (unsigned long)c->dst, (unsigned long)c->src);

    switch (ev->u.call.what) {
        case DMR_CALL_START:
            DLOG("dmr %s CC%u call%s%s%s", slot, c->colourCode,
                 c->ids ? ids : " (not named yet)",
                 c->encrypted ? ", encrypted" : "",
                 (c->options & DMR_OPT_EMERGENCY) ? ", emergency" : "");
            break;
        case DMR_CALL_UPDATE:
            DLOG("dmr %s CC%u call%s%s%s", slot, c->colourCode, ids,
                 c->lateEntry ? " (joined late)" : "",
                 c->encrypted ? ", encrypted" : "");
            break;
        case DMR_CALL_END:
            DLOG("dmr %s call end%s", slot, ids);
            break;
    }
#else
    (void)ev;
#endif
}

/**
 * The Enhanced Privacy key of the channel in use: the channel list's DMR
 * channel of this name and frequency, if it has one (a VFO has no name, and
 * no key).
 *
 * @param hz: the channel's frequency.
 * @param key: destination, 5 bytes.
 * @param keyId: destination.
 * @return true if the channel has a key.
 */
static bool channelKey(uint32_t hz, uint8_t key[DMR_CRYPT_KEY_BYTES],
                       uint8_t *keyId)
{
#ifdef CONFIG_CHLIST
    if (state.channel.name[0] == '\0')
        return false;
    for (size_t i = 0; i < chlist_channelCount(); i++) {
        struct chlistChannel c;
        if (chlist_channel(i, &c) && c.mode == OPMODE_DMR && c.rxHz == hz
            && strncmp(c.name, state.channel.name, sizeof(state.channel.name))
                   == 0)
            return chlist_dmrKey(i, key, keyId);
    }
#else
    (void)hz;
    (void)key;
    (void)keyId;
#endif
    return false;
}

/* The frequency received, for channelKey() from the receiver's events */
static uint32_t rxHz;

/* An encrypted call's privacy logged, for each timeslot (index 0 to 2) */
static bool privacyLogged[3];
/* An emergency call's alarm sounded, for each timeslot */
static bool emergencyAlerted[3];

/**
 * A call started or was named: what it is, for the call history, and the
 * alarm once for an emergency call.
 */
static void callSeen(const struct dmrEvent *ev)
{
    const struct dmrCall *c = &ev->u.call.call;
    if (c->slot > 2)
        return;

#ifdef CONFIG_REPLAY
    struct replayTag tag;
    memset(&tag, 0, sizeof(tag));
    tag.mode = OPMODE_DMR;
    tag.hz = rxHz;
    strncpy(tag.channel, state.channel.name, sizeof(tag.channel) - 1);
    tag.ids = c->ids;
    tag.group = c->group;
    tag.src = c->src;
    tag.dst = c->dst;
    replay_setTag(&tag);
#endif

    if (c->ids && (c->options & DMR_OPT_EMERGENCY)
        && !emergencyAlerted[c->slot]) {
        emergencyAlerted[c->slot] = true;
        DLOG("dmr TS%u emergency call from %lu", c->slot,
             (unsigned long)c->src);
        dmrSpeech_alert();
    }
}

/**
 * Log an encrypted call's privacy once: what its PI header says, and
 * whether the channel's key decrypts it.
 */
static void logPrivacy(const struct dmrEvent *ev, bool keyed)
{
    uint8_t slot = ev->u.voice.slot;
    if (slot > 2 || privacyLogged[slot])
        return;
    privacyLogged[slot] = true;
    if (!ev->u.voice.miKnown) {
        DLOG("dmr TS%u privacy: no PI header heard (joined late, or not "
             "DMRA privacy)",
             slot);
        return;
    }
    DLOG("dmr TS%u privacy: alg %02x, key ID %u, MI %08lx: %s", slot,
         ev->u.voice.alg, ev->u.voice.keyId, (unsigned long)ev->u.voice.mi,
         ((ev->u.voice.alg & 0x07) != 0x01) ? "not RC4, not decrypted" :
         keyed ? "decrypted with the channel's key" :
                 "no key on this channel");
}

static void onEvent(void *user, const struct dmrEvent *ev)
{
    (void)user;
    bool wanted = dmrStatus_onEvent(ev, getTick());

    switch (ev->type) {
        case DMR_EV_LOCK:
            if (ev->u.lock.locked) {
                DLOG("dmr lock: %s", syncName(ev->u.lock.sync));
            } else {
                /* With the signal level: a strong one means the signal was
                 * still there, and the receiver lost it */
                rssi_t rssi = radio_getRssi();
                DLOG("dmr lock lost (%d dBm)", (int)rssi);
#ifdef C62_BASEBAND_DUMP_TRIGGER
                /* A recording of a lock lost on a strong signal, a few
                 * seconds before and after it (baseband_dump_c62.h); not
                 * the end of a transmission */
                if (rssi > -80)
                    baseband_dump_trigger();
#endif
            }
            break;
        case DMR_EV_CALL:
            if (ev->u.call.what != DMR_CALL_UPDATE
                && ev->u.call.call.slot <= 2) {
                privacyLogged[ev->u.call.call.slot] = false;
                emergencyAlerted[ev->u.call.call.slot] = false;
            }
            if (wanted)
                logCall(ev);
            if (wanted && ev->u.call.what != DMR_CALL_END)
                callSeen(ev);
            break;
        case DMR_EV_VOICE: {
            if (!wanted)
                break;
            if (!ev->u.voice.encrypted) {
                dmrSpeech_burst(ev->u.voice.slot, ev->u.voice.bits,
                                ev->u.voice.soft);
                break;
            }
            /* Privacy scrambles the speech: played only decrypted, with
             * the channel's key, for Enhanced Privacy (RC4) from its PI
             * header */
            uint8_t key[DMR_CRYPT_KEY_BYTES], keyId;
            bool keyed = channelKey(rxHz, key, &keyId);
            logPrivacy(ev, keyed);
            if (ev->u.voice.miKnown && (ev->u.voice.alg & 0x07) == 0x01
                && keyed)
                dmrSpeech_burstCrypt(ev->u.voice.slot, ev->u.voice.bits,
                                     ev->u.voice.soft, key, ev->u.voice.mi,
                                     ev->u.voice.pos);
            break;
        }
        case DMR_EV_DATA:
            if (ev->u.data.dataType == DMR_DT_CSBK && ev->u.data.crcOk)
                DLOG("dmr TS%u CC%u CSBK opcode %u", ev->u.data.slot,
                     ev->u.data.colourCode, ev->u.data.csbko);
            break;
    }
}

OpMode_DMR::OpMode_DMR()
    : startRx(false)
    , startTx(false)
    , dvTx(false)
    , dataErrors(0)
    , settle(SETTLE_SAMPLES)
    , freq(0)
    , basebandPath(-1)
    , basebandId(-1)
{
}

OpMode_DMR::~OpMode_DMR()
{
    disable();
}

/**
 * A signal with no call to show (a call before its link control, idle
 * data) is shown as "CC n" only when the filter would let a call of it
 * through: Moni TG on, and Moni CC on or the channel's colour code. A
 * call the filter drops shows nothing at all.
 */
static bool lockShown(const rtxStatus_t *rtx, const struct dmrStatus *s)
{
    uint8_t f = rtx->dv.nxdn_96;
    uint8_t cc = (f & 0x80u) ? (f & 15u) : 1u;

    if (!(rtx->dmr_moni & 2u))
        return false;
    if (rtx->dmr_moni & 1u)
        return true;
    return s->ccKnown && s->colourCode == cc;
}

/** The channel's timeslot from its DMR flags (TS2 when unset) */
static uint8_t dmrChannelSlot(uint8_t f)
{
    return ((f & 0xA0u) == 0xA0u) ? DMR_SLOTS_1 : DMR_SLOTS_2;
}

void OpMode_DMR::applyFilter(const rtxStatus_t *rtx)
{
    uint8_t f = rtx->dv.nxdn_96;
    uint8_t slots = DMR_SLOTS_BOTH;
    uint8_t cc = 0;

    /*
     * Slot heard: the channel's own timeslot (a VFO's too), the one it
     * transmits on, unless Settings > Digital > DMR > Moni TS is on
     * (both slots). Colour: Moni CC → any; else channel CC.
     */
    if (rtx->opMode == OPMODE_AUTO)
        slots = DMR_SLOTS_BOTH; /* Auto's hand-over: a monitor */
    else if (state.settings.dmrSlotFilter != 3)
        slots = dmrChannelSlot(f);
    if (!(rtx->dmr_moni & 1u))
        cc = (uint8_t)(((f & 0x80u) ? (f & 15u) : 1u) + 1u);
    dmrStatus_setFilter(slots, cc);
    dmrStatus_setHold(dmr_hold_ms(state.settings.dmrHold));
    dmrStatus_setTalkgroups((rtx->dmr_moni & 2u) != 0, rtx->dmr_tg,
                            rtx->dmr_ntg, rtx->dv.dpmr_own);
}

void OpMode_DMR::enterDvTx(rtxStatus_t *rtx)
{
    if (dvTx)
        return;
    stopSampling();
    dmrLink_reset(&receiver);
    dmrSpeech_stop();
    dv_io_begin(DV_KIND_DMR);
    rtx->opStatus = RX; /* dv_io_update promotes to TX on PTT */
    dvTx = true;
    startTx = false;
}

void OpMode_DMR::leaveDvTx(void)
{
    if (!dvTx)
        return;
    dv_io_end();
    dvTx = false;
    dmrSpeech_setMode(OPMODE_DMR);
    dmrSpeech_start();
    startRx = true;
}

void OpMode_DMR::reset()
{
    settle = SETTLE_SAMPLES;
    dmrLink_reset(&receiver);
    dmrStatus_reset(freq);
#ifdef CONFIG_TETRA_LOG
    if (freq != 0)
        DLOG("dmr start on %lu.%05lu", (unsigned long)(freq / 1000000),
             (unsigned long)(freq % 1000000 / 10));
    lastSignalLog = getTick();
#endif
}

void OpMode_DMR::enable()
{
    static bool initialised;

    if (!initialised) {
        dmrLink_init(&receiver, onEvent, NULL);
        initialised = true;
    }
    freq = 0;
    chanKey = 0;
    dvTx = false;
    reset();
    startRx = true;
    dmrSpeech_setMode(OPMODE_DMR);
    dmrSpeech_start();
#ifdef __ZEPHYR__
    if (!rxPrioRaised) {
        rxPrio = k_thread_priority_get(k_current_get());
        /* Above the speech decoder (DmrSpeech.h) */
        k_thread_priority_set(k_current_get(), (rxPrio > DMR_RX_PRIORITY) ?
                                                   DMR_RX_PRIORITY :
                                                   rxPrio);
        rxPrioRaised = true;
    }
#endif
}

void OpMode_DMR::disable()
{
    startRx = false;
    startTx = false;
#ifdef __ZEPHYR__
    if (rxPrioRaised) {
        k_thread_priority_set(k_current_get(), rxPrio);
        rxPrioRaised = false;
    }
#endif
    if (dvTx) {
        dv_io_end();
        dvTx = false;
    }
#ifdef CONFIG_DMR_TX
    if (txStream >= 0 || txPath >= 0) {
        txEnd();
        platform_ledOff(RED);
    }
#ifdef CONFIG_VOX
    if (voxMonitoring)
        audio_setMicMonitor(false);
    voxMonitoring = false;
    voxKeyed = false;
#endif
#endif
    dmrSpeech_stop();
    stopSampling();
    radio_disableRtx();
    platform_ledOff(GREEN);
    dmrLink_reset(&receiver);
    dmrStatus_reset(0);
}

void OpMode_DMR::startSampling()
{
    basebandPath = audioPath_request(SOURCE_RTX, SINK_MCU, PRIO_RX);
    basebandId = audioStream_start(basebandPath, baseband, 2 * HALF_SAMPLES,
                                   DMR_DEMOD_IN_RATE,
                                   STREAM_INPUT | BUF_CIRC_DOUBLE);
}

void OpMode_DMR::stopSampling()
{
    if (basebandId >= 0)
        audioStream_terminate(basebandId);
    if (basebandPath >= 0)
        audioPath_release(basebandPath);
    basebandId = -1;
    basebandPath = -1;
}

#ifdef CONFIG_DMR_TX
#ifdef CONFIG_VOX
/**
 * VOX, as in FM (OpMode_FM.cpp): keys up when the microphone is loud
 * enough, not while a DMR signal is heard or just after, and unkeys after
 * the hang time without speech or after VOX_MAX_MS.
 *
 * @param rtx: the rtx status.
 * @param busy: a DMR signal is heard.
 * @return true while VOX wants the transmitter keyed.
 */
static bool voxUpdate(const rtxStatus_t *rtx, bool busy)
{
    uint8_t level = state.settings.voxLevel;
    long long now = getTick();
    bool on = (level != 0) && (rtx->pttDisable == 0);

    if (on != voxMonitoring) {
        audio_setMicMonitor(on);
        voxMonitoring = on;
    }
    if (!on) {
        voxKeyed = false;
        voxWaitQuiet = false;
        return false;
    }

    if (busy)
        voxBusy = now;

    bool loud = platform_getMicLevel() >= vox_threshold(level);
    if (voxKeyed) {
        if (loud)
            voxLoud = now;
        if ((now - voxLoud) > (long long)vox_hangMs(state.settings.voxDelay))
            voxKeyed = false;
        else if ((now - voxStart) > VOX_MAX_MS) {
            voxKeyed = false;
            voxWaitQuiet = true;
        }
        return voxKeyed;
    }

    if (voxWaitQuiet) {
        if (!loud)
            voxWaitQuiet = false;
        return false;
    }

    if (loud && (rtx->opStatus != TX) && !busy
        && ((now - voxBusy) > VOX_RX_GUARD_MS)) {
        voxKeyed = true;
        voxLoud = now;
        voxStart = now;
    }
    return voxKeyed;
}
#endif

/**
 * @param rtx: the rtx status.
 * @return true while PTT or VOX keys the transmitter.
 */
static bool txKeyed(const rtxStatus_t *rtx)
{
    bool ptt = platform_getPttStatus();
    bool vox = false;
#ifdef CONFIG_VOX
    vox = voxUpdate(rtx, receiver.locked);
#endif
    if ((rtx->opStatus != TX) && (ptt || vox))
        txByPtt = ptt;
    return ptt || vox;
}

#ifdef CONFIG_VOX
bool dmrTxVox(const rtxStatus_t *rtx, bool busy)
{
    return voxUpdate(rtx, busy);
}

void dmrTxVoxOff(void)
{
    if (voxMonitoring)
        audio_setMicMonitor(false);
    voxMonitoring = false;
    voxKeyed = false;
}
#endif

/** @return true if PTT or VOX asks for a transmission allowed here */
static bool txWanted(const rtxStatus_t *rtx)
{
    return txKeyed(rtx) && !rtx->pttDisable;
}

#ifdef CONFIG_ROGER_BEEP
/**
 * Play a talk permit tone in the radio's own speaker, blocking until it
 * ends, before the transmitter keys up (the player shared by every mode).
 *
 * @param style: talk permit style, 0 for none.
 */
static void playTalkPermit(uint8_t style)
{
    talkPermit_playLocal(style);
}

void dmrTxTalkPermit(uint8_t style)
{
    playTalkPermit(style);
}
#endif

/** Start a call: the transmitter on, the modulator's output stream open */
static bool txBegin(const rtxStatus_t *rtx)
{
    float dc = 0;
    for (size_t i = 0; i < M17::rrc_taps_48k.size(); i += DMR_MOD_SPS)
        dc += M17::rrc_taps_48k[i];
    float outer = 3.0f * M17_RRC_GAIN * dc * DMR_OVER_M17;
#if defined(PLATFORM_C62)
    /* The modulator inverts, as for M17 (OpMode_M17.cpp invertTxPhase) */
    outer = -outer;
#endif
    dmrMod_init(&txMod, outer);

    txCall.group = true;
    /* Prefer channel TG / radio DMR ID when the Super62 settings are unset */
    if (state.settings.dmrTxTg != 0)
        txCall.dst = dmrTx_talkgroup(state.settings.dmrTxTg);
    else if (rtx->dv.dpmr_called != 0)
        txCall.dst = rtx->dv.dpmr_called & DMR_TX_ID_MAX;
    else
        txCall.dst = dmrTx_talkgroup(0);
    if (state.dmr.my_id != 0)
        txCall.src = state.dmr.my_id & DMR_TX_ID_MAX;
    else
        txCall.src = dmrTx_radioId(state.settings.dmrTxId);
    if (state.settings.dmrTxCc != 0)
        txCc = dmrTx_colourCode(state.settings.dmrTxCc);
    else if ((rtx->dv.nxdn_96 & 0x80u) != 0)
        txCc = (uint8_t)(rtx->dv.nxdn_96 & 15u);
    else
        txCc = dmrTx_colourCode(0);
    /* A channel with a key: encrypted, from a new MI, never 0 */
    txEncrypted = channelKey(rtx->txFrequency, txKey, &txKeyId);
    txCall.privacy = txEncrypted;
#ifdef __ZEPHYR__
    txMi = k_cycle_get_32() ^ ((uint32_t)getTick() << 16);
#else
    txMi = (uint32_t)getTick() * 2654435761u;
#endif
    if (txMi == 0)
        txMi = 1;
    txSeq = 0;
    txLeft = TX_TERMINATORS;
    txEnding = false;
    txFinishing = false;
    txStart = getTick();
    txLast = 0;
    txGapMax = 0;
#ifdef __ZEPHYR__
    /*
     * Above the speech encoder (same priority, no time slicing) while
     * sending: a burst late by more than a period goes out repeated or
     * garbled. The encoder's thread is at the lowest priority already
     */
    if (!txPrioRaised) {
        txPrio = k_thread_priority_get(k_current_get());
        k_thread_priority_set(k_current_get(), txPrio - 1);
        txPrioRaised = true;
    }
#endif

    memset(txBuffer, 0, sizeof(txBuffer));
    bool voice = dmrTxVoice_start();
    radio_enableTx();
    txPath = audioPath_request(SOURCE_MCU, SINK_RTX, PRIO_TX);
    if (txPath < 0)
        return false;
    txStream = audioStream_start(txPath, txBuffer, 2 * DMR_MOD_PERIOD_SAMPLES,
                                 DMR_MOD_RATE, STREAM_OUTPUT | BUF_CIRC_DOUBLE);
    if (txStream < 0)
        return false;
    txIdle = outputStream_getIdleBuffer(txStream);
    DLOG("dmr tx on %lu.%05lu: TG %lu from %lu, CC%u, %s",
         (unsigned long)(rtx->txFrequency / 1000000),
         (unsigned long)(rtx->txFrequency % 1000000 / 10),
         (unsigned long)txCall.dst, (unsigned long)txCall.src, txCc,
         voice ? "speech" : "silence");
    if (txEncrypted)
        DLOG("dmr tx encrypted: Enhanced Privacy, key ID %u, MI %08lx", txKeyId,
             (unsigned long)txMi);
    return true;
}

/** End the call: the stream, the transmitter */
static void txEnd(void)
{
    if (txStream >= 0)
        audioStream_stop(txStream);
    if (txPath >= 0)
        audioPath_release(txPath);
    txStream = -1;
    txPath = -1;
    radio_disableRtx();
    dmrTxVoice_stop();
#ifdef __ZEPHYR__
    if (txPrioRaised) {
        k_thread_priority_set(k_current_get(), txPrio);
        txPrioRaised = false;
    }
#endif
    uint32_t frames, underruns, encodeUs, micPeak, micRms, micGain;
    dmrTxVoice_stats(&frames, &underruns, &encodeUs);
    dmrTxVoice_micLevel(&micPeak, &micRms, &micGain);
    DLOG("dmr tx off: %u bursts, %lu ms, gap up to %lu ms", txSeq,
         (unsigned long)(getTick() - txStart), (unsigned long)txGapMax);
    DLOG("dmr tx speech: %lu frames, %lu bursts silent, encode up to %lu us",
         (unsigned long)frames, (unsigned long)underruns,
         (unsigned long)encodeUs);
    DLOG("dmr tx mic: peak %lu, rms %lu, gain x%lu", (unsigned long)micPeak,
         (unsigned long)micRms, (unsigned long)micGain);
}

/**
 * Send the call's next burst, one 60 ms period.
 *
 * @return false once the call is over.
 */
static bool txNext(const rtxStatus_t *rtx)
{
    uint8_t bits[DMR_BURST_BITS];

    /* Let go (or VOX quiet): the speech said by then and the roger beep go
     * out, then the call ends at the end of a superframe */
    if (!txFinishing && !txKeyed(rtx)) {
        size_t n = 0;
#ifdef CONFIG_ROGER_BEEP
        static uint16_t tones[ROGER_BEEP_MAX_FRAMES];
        n = rogerBeep_frames(state.settings.rogerBeep, tones,
                             ROGER_BEEP_MAX_FRAMES);
        dmrTxVoice_finish(tones, n);
#else
        dmrTxVoice_finish(NULL, n);
#endif
        txFinishing = true;
        txFinishStart = getTick();
    }

    if (txSeq < TX_HEADERS) {
        /* Encrypted: the last header is the PI header, with the MI */
        if (txEncrypted && txSeq == TX_HEADERS - 1)
            dmrTx_piBurst(bits, txCc, DMR_CRYPT_ALG_RC4, txKeyId, txMi,
                          txCall.dst);
        else
            dmrTx_lcBurst(bits, txCc, DMR_DT_VOICE_LC_HEADER, &txCall);
    } else if (!txEnding) {
        static uint8_t speech[216];
        unsigned n = (txSeq - TX_HEADERS) % 6;
        /* Each superframe after the first: the next MI */
        if (txEncrypted && n == 0 && txSeq != TX_HEADERS)
            txMi = dmrCrypt_nextMi(txMi);
        if (!dmrTxVoice_burst(speech, txEncrypted ? txKey : NULL, txMi, n))
            dmrTx_silence(speech);
        dmrTx_voiceBurst(bits, txCc, n, &txCall, speech);
        if ((n == 5) && txFinishing
            && (dmrTxVoice_drained()
                || (getTick() - txFinishStart > TX_FINISH_MAX_MS)))
            txEnding = true;
    } else if (txLeft > 0) {
        dmrTx_lcBurst(bits, txCc, DMR_DT_TERMINATOR_LC, &txCall);
        txLeft--;
    } else {
        return false;
    }

    dmrMod_period(&txMod, bits, txIdle);
    outputStream_sync(txStream, true);
    txIdle = outputStream_getIdleBuffer(txStream);
    long long now = getTick();
    if (txLast != 0 && now - txLast > txGapMax)
        txGapMax = now - txLast;
    txLast = now;
    txSeq++;
    return true;
}
#endif

/* Lock or call, written by update(), read by rxSquelchOpen() */
static volatile bool rxOpen;

bool OpMode_DMR::rxSquelchOpen()
{
    return rxOpen;
}

/**
 * The call a PTT answers, taken as the PTT goes down, and the channel's
 * values kept (rtx from the UI's configuration).
 */
static void replyLatch(rtxStatus_t *rtx)
{
    struct dmrStatus s;
    struct dmrCall c;
    long long now = getTick();

    replyLatched = true;
    replyOn = false;
    dmr_getStatus(&s);
    if (s.tunedHz != rtx->rxFrequency || !dmr_replyTarget(&s, now, &c))
        return;

    uint8_t f = rtx->dv.nxdn_96;
    uint32_t tg = rtx->dv.dpmr_called;

    /* The colour code heard with Moni CC, else the channel's */
    if (rtx->dmr_moni & 1u)
        f = (uint8_t)(0x80u | (f & 0x70u) | (c.colourCode & 15u));
    else if (!(f & 0x80u))
        f = (uint8_t)(0x80u | (f & 0x70u) | 1u);
    if (c.slot == 1)
        f |= 0x20u;
    else if (c.slot == 2)
        f &= (uint8_t)~0x20u;
    if (c.ids) {
        if (c.group) {
            tg = c.dst;
            f &= (uint8_t)~0x10u;
        } else {
            /* A private call is answered to its caller */
            tg = c.src;
            f |= 0x10u;
        }
    }
    replyFlags = f;
    replyTg = tg;
    replyOn = true;
    dmrStatus_setAnswer(true, f, tg);
    RLOG("dmr tx: answers TS%u %s %lu, CC%u", (unsigned)c.slot,
         (f & 0x10u) ? "ID" : "TG", (unsigned long)tg, (unsigned)(f & 15u));
}

void OpMode_DMR::update(rtxStatus_t *const rtx, const bool newCfg)
{
    /* The answer over the channel's values while the PTT keys it */
    if (newCfg || !replyOn) {
        chanFlags = rtx->dv.nxdn_96;
        chanTg = rtx->dv.dpmr_called;
    }
    if (replyOn) {
        rtx->dv.nxdn_96 = replyFlags;
        rtx->dv.dpmr_called = replyTg;
    }

    /*
     * Transmit via OpenRTX dv_link (channel TG/CC/TS, mbevocoder). Super62
     * CONFIG_DMR_TX remains available for builds that enable it instead.
     */
#ifndef CONFIG_DMR_TX
    if (dvTx) {
        dv_io_update(rtx);
        if (wakeTx && rtx->opStatus != TX) {
            /* Woken: listen for the downlink, the PTT still held */
            wakeTx = false;
            leaveDvTx();
            listening = true;
            listenFrom = getTick();
            rtx->opStatus = OFF;
            startRx = true;
            return;
        }
        if (rtx->opStatus != TX && !platform_getPttStatus()) {
            leaveDvTx();
            rtx->opStatus = OFF;
            startRx = true;
        }
        return;
    }
    if (!platform_getPttStatus()) {
        listening = false;
        pttBlocked = false;
        if (replyLatched) {
            /* Answered: the call's hold starts again; the channel back */
            if (replyOn) {
                dmrStatus_touchFocus(getTick());
                rtx->dv.nxdn_96 = chanFlags;
                rtx->dv.dpmr_called = chanTg;
            }
            replyLatched = false;
            replyOn = false;
            dmrStatus_setAnswer(false, 0, 0);
        }
    } else if (!replyLatched && !dvTx) {
        replyLatch(rtx);
        if (replyOn) {
            rtx->dv.nxdn_96 = replyFlags;
            rtx->dv.dpmr_called = replyTg;
        }
    }
    if (platform_getPttStatus() && rtx->pttDisable == 0 && !pttBlocked &&
        (rtx->opStatus == RX || rtx->opStatus == OFF) &&
        freq_mode_tx_allowed(OPMODE_DMR) &&
        freq_tx_permitted(rtx->txFrequency, false)) {
        bool rpt = rtx->txFrequency != rtx->rxFrequency;
        long long now = getTick();
        bool fresh = dlFreq == rtx->rxFrequency && now - dlTick < DL_FRESH_MS;
        bool go = true;

        if (rpt && listening) {
            /* Wait for the downlink woken, a while at most */
            fresh = fresh && dlTick > listenFrom;
            go = fresh || now - listenFrom > DL_LISTEN_MS;
            if (go && !fresh) {
                /* Nothing answered: no call, a tone and a notice */
                RLOG("dmr tx: the repeater does not answer");
                dmrStatus_noRepeater(now);
                dmrSpeech_noAnswer();
                listening = false;
                pttBlocked = true;
                go = false;
            }
        }
        if (go && rpt && !fresh && !listening) {
            RLOG("dmr tx: no downlink, waking the repeater");
            dv_link_dmr_plan(1, 1, 0, 0, 0, 0);
            enterDvTx(rtx);
            dv_io_update(rtx);
            dv_io_close();
            wakeTx = true;
            return;
        }
        if (go) {
            uint8_t want = dmrChannelSlot(rtx->dv.nxdn_96);
            long long sync = (dlPhase16 + 8) / 16 + ((want == 1) ? 0 : 30);

            if (rpt)
                RLOG("dmr tx: %s, TS%u, timing %d ms, late up to %d ms",
                     fresh ? "on the downlink" : "no downlink heard",
                     (unsigned)want, rptTimingMs(), dlLate16 / 16);
            dv_link_dmr_plan(rpt && !fresh, 0, rpt && fresh, sync,
                             rptTimingMs(), tsGate());
            listening = false;
            enterDvTx(rtx);
            dv_io_update(rtx);
            return;
        }
    }
#endif

    switch (rtx->opStatus) {
        case OFF:
            radio_disableRtx();
#ifdef CONFIG_DMR_TX
            if (txWanted(rtx)) {
                rtx->opStatus = TX;
                startTx = true;
                return;
            }
#endif
            if (startRx) {
                rtx->opStatus = RX;
                return;
            }
            sleepFor(0, 30);
            return;

        case RX:
#ifdef CONFIG_DMR_TX
            if (txWanted(rtx)) {
                stopSampling();
                dmrLink_reset(&receiver);
                rtx->opStatus = TX;
                startTx = true;
                return;
            }
#endif
            break;

#ifdef CONFIG_DMR_TX
        case TX:
            if (startTx) {
                startTx = false;
#ifdef CONFIG_ROGER_BEEP
                if (txByPtt)
                    playTalkPermit(state.settings.talkPermit);
#endif
                platform_ledOn(RED);
                if (!txBegin(rtx)) {
                    DLOG("dmr tx: no output stream");
                    txEnd();
                    platform_ledOff(RED);
                    rtx->opStatus = OFF;
                    startRx = true;
                    return;
                }
            }
            if (!txNext(rtx)) {
                txEnd();
                platform_ledOff(RED);
                rtx->opStatus = OFF;
                startRx = true;
            }
            return;
#endif

        default:
            rtx->opStatus = OFF;
            startRx = true;
            return;
    }

    if (startRx) {
        startSampling();
        radio_enableRx();
        startRx = false;
    }

    if (newCfg)
        applyFilter(rtx);

    /* A new frequency: a new signal */
    if ((newCfg || freq == 0) && rtx->rxFrequency != freq) {
        freq = rtx->rxFrequency;
        reset();
        applyFilter(rtx);
    } else if (newCfg) {
        /*
         * The same signal through another filter (a channel on the other
         * timeslot, Moni TS): the calls in progress are shown or hidden
         * now, as their voice is, not at their next event
         */
        uint8_t shown = dmrStatus_refilter();
        struct dmrStatus s;

        dmr_getStatus(&s);
        for (unsigned i = 0; i < 3; i++) {
            if (!(shown & (1u << i)))
                continue;
            struct dmrEvent ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = DMR_EV_CALL;
            ev.u.call.what = DMR_CALL_UPDATE;
            ev.u.call.call = s.slot[i].call;
            logCall(&ev);
            callSeen(&ev);
        }
    }

    /*
     * Another channel (its values, not an answer's): nothing held from the
     * last one, and its own timeslot first when both are busy
     */
    if (newCfg || chanKey == 0) {
        uint32_t key = 2166136261u;
        uint32_t v[4] = { rtx->rxFrequency, chanFlags, chanTg,
                          (uint32_t)rtx->opMode << 8 | rtx->dmr_ntg };

        for (unsigned i = 0; i < 4; i++)
            key = (key ^ v[i]) * 16777619u;
        for (unsigned i = 0; i < rtx->dmr_ntg && i < DMR_CONTACT_MAX; i++)
            key = (key ^ rtx->dmr_tg[i]) * 16777619u;
        if (key == 0)
            key = 1;
        if (key != chanKey) {
            chanKey = key;
            dmrStatus_newChannel((rtx->opMode == OPMODE_AUTO) ?
                                     (uint8_t)DMR_SLOTS_BOTH :
                                     dmrChannelSlot(chanFlags),
                                 getTick());
        }
    }
    rxHz = freq;

    if (audioPath_getStatus(basebandPath) != PATH_OPEN) {
        sleepFor(0, 10);
        return;
    }

    /* A failed read means samples were lost: the bursts' timing jumped */
    dataBlock_t block = inputStream_getData(basebandId);
    if (block.data == NULL) {
        if (dataErrors++ == 0) {
            dmrLink_reset(&receiver);
            DLOG("dmr samples lost: resync");
        } else {
            sleepFor(0, 10);
        }
        return;
    }
    dataErrors = 0;

    if (settle > 0) {
        settle -= (block.len < settle) ? block.len : settle;
        return;
    }

#if defined(__ZEPHYR__) && defined(CONFIG_TETRA_LOG)
    uint32_t start = k_cycle_get_32();
#endif
    long long blockTick = getTick();
    dmrLink_process(&receiver, block.data, (unsigned)block.len);
    if (receiver.bsBursts != dlBursts) {
        /* The block ended about now: its last sample is demod.n */
        uint32_t back = receiver.demod.n - receiver.bsSyncSample;
        long long t16 = blockTick * 16 -
                        (long long)back * 16000 * DMR_DEMOD_DECIM /
                            DMR_DEMOD_IN_RATE;

        /* As a TS1 sync: TS2's comes 30 ms after it */
        if (receiver.bsSlot == 2)
            t16 -= 30 * 16;
        if (dlFreq != freq || blockTick - dlTick > DL_FRESH_MS) {
            dlPhase16 = t16;
            dlLate16 = 0;
        } else {
            long long d = (t16 - dlPhase16) % (60 * 16);

            if (d > 30 * 16)
                d -= 60 * 16;
            else if (d <= -30 * 16)
                d += 60 * 16;
            if (d < 0) {
                dlPhase16 += d;
            } else {
                dlPhase16 += d / 32;
                if (d > dlLate16)
                    dlLate16 = (int)d;
            }
        }
        dlBursts = receiver.bsBursts;
        dlTick = blockTick;
        dlSlot = receiver.bsSlot;
        dlFreq = freq;
    }
#if defined(__ZEPHYR__) && defined(CONFIG_TETRA_LOG)
    /* Processing time against the samples' time, for the log */
    busyCycles += k_cycle_get_32() - start;
    busySamples += (uint32_t)block.len;
#endif
    dmrStatus_setDemod(receiver.error, dmrLink_inverted(&receiver),
                       receiver.goodBursts, receiver.badBursts);

#ifdef CONFIG_TETRA_LOG
    /* Each second of a lock: what changes when the speech goes bad */
    static long long lastSecondLog;
    static uint32_t secBad, secMisses, secFrames, secErrors;
    if (receiver.locked && getTick() - lastSecondLog >= 1000) {
        lastSecondLog = getTick();
        uint32_t f = 0, e = 0;
#ifdef CONFIG_DMR_VOICE
        uint32_t p, b, d;
        dmrSpeech_stats(&f, &e, &p, &b, &d);
#endif
        DLOG("dmr 1s: %d dBm, symbol error %u%%, dc %d, level %d, frac %d%%, "
             "+%lu bad bursts, +%lu syncs missed, +%lu frames, +%lu bit "
             "errors",
             radio_getRssi(), (unsigned)(receiver.error * 100.0f),
             (int)receiver.demod.dc, (int)receiver.demod.level,
             (int)(receiver.demod.frac * 100.0f),
             (unsigned long)(receiver.badBursts - secBad),
             (unsigned long)(receiver.demod.syncMisses - secMisses),
             (unsigned long)(f - secFrames), (unsigned long)(e - secErrors));
        secBad = receiver.badBursts;
        secMisses = receiver.demod.syncMisses;
        secFrames = f;
        secErrors = e;
    }

    if (getTick() - lastSignalLog >= LOG_SIGNAL_MS) {
        lastSignalLog = getTick();
        unsigned load = 0;
#ifdef __ZEPHYR__
        if (busySamples != 0) {
            uint64_t sampleCycles = (uint64_t)busySamples
                                  * sys_clock_hw_cycles_per_sec()
                                  / DMR_DEMOD_IN_RATE;
            load = (unsigned)((uint64_t)busyCycles * 100 / sampleCycles);
        }
        busyCycles = 0;
        busySamples = 0;
#endif
        DLOG("dmr signal %d dBm, %s, symbol error %u%%, bursts %lu ok %lu "
             "bad%s, cpu %u%%",
             radio_getRssi(), receiver.locked ? "locked" : "no lock",
             (unsigned)(receiver.error * 100.0f),
             (unsigned long)receiver.goodBursts,
             (unsigned long)receiver.badBursts,
             dmrLink_inverted(&receiver) ? ", inverted" : "", load);
        if (receiver.demod.syncMisses != 0)
            DLOG("dmr sync: %lu missed, the last: score %u%%, %u symbols "
                 "wrong, spread %u%%, level %u%% (passing: score 60%%, "
                 "4 wrong, spread 50%%)",
                 (unsigned long)receiver.demod.syncMisses,
                 (unsigned)(receiver.demod.missScore * 100.0f),
                 (unsigned)receiver.demod.missErrors,
                 (unsigned)(receiver.demod.missSpread * 100.0f),
                 (unsigned)(receiver.demod.missLevel * 100.0f));
#ifdef CONFIG_DMR_VOICE
        uint32_t frames, errors, played, busy, decodeUs;
        dmrSpeech_stats(&frames, &errors, &played, &busy, &decodeUs);
        if (frames != 0)
            DLOG("dmr speech: %lu frames, %lu bit errors, %lu played, "
                 "%lu busy, decode slowest %lu us (not a call's first frame)",
                 (unsigned long)frames, (unsigned long)errors,
                 (unsigned long)played, (unsigned long)busy,
                 (unsigned long)decodeUs);
        uint32_t dropped, late, delayMs, decodeAvgUs;
        dmrSpeech_queueStats(&dropped, &late, &delayMs, &decodeAvgUs);
        if (frames != 0)
            DLOG("dmr speech queue: %lu dropped, %lu late, waited up to "
                 "%lu ms, decode %lu us on average",
                 (unsigned long)dropped, (unsigned long)late,
                 (unsigned long)delayMs, (unsigned long)decodeAvgUs);
#ifdef PLATFORM_C62
        {
            uint32_t under, minQ, gap;
            csk6codec_speakerStats(&under, &minQ, &gap);
            if (frames != 0)
                DLOG("dmr speaker: %lu underruns in all, DSP queue down to "
                     "%lu ms, writes up to %lu ms apart",
                     (unsigned long)under, (unsigned long)minQ,
                     (unsigned long)gap);
        }
#endif
#endif
    }
#endif

    struct dmrStatus s;
    dmr_getStatus(&s);
    {
        const struct dmrStatusCall *c = dmr_shownCall(&s, getTick());

        if (c != NULL) {
            const struct dmrCall *call = &c->call;

            platform_ledOn(GREEN);
            rtx->dv_synced = 1;
            /*
             * Same "src > dst" shape as dv_link: the caller card parses
             * it; TS/CC chips come from dmr_shownCall in the UI.
             */
            if (call->ids) {
                /* Contact names, as dv_link gave them to the card */
                const char *sn = dmr_contact_name(rtx->dmr_contacts,
                                                  call->src, true);
                const char *dn = dmr_contact_name(rtx->dmr_contacts,
                                                  call->dst, !call->group);
                char src[12], dst[13];

                if (sn != NULL)
                    snprintf(src, sizeof(src), "%.11s", sn);
                else
                    snprintf(src, sizeof(src), "%lu",
                             (unsigned long)call->src);
                if (dn != NULL)
                    snprintf(dst, sizeof(dst), "%.11s", dn);
                else
                    snprintf(dst, sizeof(dst), call->group ? "TG%lu" : "%lu",
                             (unsigned long)call->dst);
                snprintf(rtx->dv_rx, sizeof(rtx->dv_rx), "%s > %s", src,
                         dst);
            } else {
                snprintf(rtx->dv_rx, sizeof(rtx->dv_rx), "DMR");
            }
        } else if (receiver.locked && lockShown(rtx, &s)) {
            platform_ledOff(GREEN);
            rtx->dv_synced = 1;
            if (s.ccKnown)
                snprintf(rtx->dv_rx, sizeof(rtx->dv_rx), "CC%u",
                         s.colourCode);
            else
                snprintf(rtx->dv_rx, sizeof(rtx->dv_rx), "DMR lock");
        } else {
            platform_ledOff(GREEN);
            rtx->dv_synced = 0;
            rtx->dv_rx[0] = '\0';
        }
        rxOpen = rtx->dv_synced != 0;
    }
}
