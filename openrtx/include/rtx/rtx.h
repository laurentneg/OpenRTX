/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef RTX_H
#define RTX_H

#include "core/datatypes.h"
#include <stdint.h>
#include "core/cps.h"
#include "core/dv_config.h"
#include <pthread.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t opMode;         /**< Operating mode (FM, DMR, ...) */

    uint8_t bandwidth  : 2; /**< Channel bandwidth              */
    uint8_t txDisable  : 1; /**< Hard channel TX lockout        */
    uint8_t pttDisable : 1; /**< PTT/voice TX gate              */
    uint8_t scan       : 1; /**< Scan enabled                   */
    uint8_t opStatus   : 2; /**< Operating status (OFF, ...)    */
    uint8_t            : 1; /**< Padding to 8 bits              */

    freq_t rxFrequency;     /**< RX frequency, in Hz           */
    freq_t txFrequency;     /**< TX frequency, in Hz           */

    uint32_t txPower;       /**< TX power, in mW               */
    uint8_t sqlLevel;       /**< Squelch opening level         */

    uint16_t rxToneEn : 1;  /**< RX CTC/DCS tone enable        */
    uint16_t rxTone   : 15; /**< RX CTC/DCS tone               */

    uint16_t txToneEn : 1;  /**< TX CTC/DCS tone enable        */
    uint16_t txTone   : 15; /**< TX CTC/DCS tone               */
                            /*   0.1 Hz, or fm_tone_value() for DCS */

    bool     toneEn;
    uint16_t toneHz;        /**< Tone burst frequency, in Hz   */

    uint8_t can     : 4; /**< M17 Channel Access Number     */
    uint8_t canRxEn : 1; /**< M17 Check CAN on RX           */
    uint8_t rxDcs   : 1; /**< The RX tone is a DCS code     */
    uint8_t txDcs   : 1; /**< The TX tone is a DCS code     */
    uint8_t         : 1;

    char     source_address[10];       /**< M17 call source address    */
    char     destination_address[10];  /**< M17 call routing address   */
    bool     invertRxPhase;            /**< M17 RX phase inversion     */
    bool     lsfOk;                    /**  M17 LSF is valid           */
    char     M17_dst[10];              /**  M17 LSF destination        */
    char     M17_src[10];              /**  M17 LSF source             */
    uint8_t  M17_can_rx;               /**  CAN from the received LSF  */
    bool     M17_clear;                /**  Clear voice, audio open    */
    char     M17_link[10];             /**  M17 LSF traffic originator */
    char     M17_refl[10];             /**  M17 LSF reflector module   */
    char     M17_meta_text[53];        /**< M17 Meta Text              */

    uint32_t tetra_issi;               /**< Own TETRA ISSI (0=unset)   */
    uint32_t tetra_groups[16];         /**< Selected GSSI list         */
    uint8_t  tetra_ngroups;            /**< Number of selected GSSIs   */
    bool     tetra_promiscuous;        /**< Listen to all TETRA calls  */

    dvConfig_t dv;                     /**< D-STAR, NXDN and dPMR IDs  */
    uint32_t dmr_tg[DMR_CONTACT_MAX];  /**< DMR talkgroups received    */
    uint8_t  dmr_ntg;                  /**< Entries used in dmr_tg     */
    uint8_t  dmr_moni;                 /**< Bit 0 any CC, bit 1 any TG */
    const dmrEntry_t *dmr_contacts;  /**< Names shown on receive     */
    char     dv_rx[21];                /**< Last decoded peer text     */
    char     dstar_my[9];              /**< D-STAR header received:    */
    char     dstar_sfx[5];             /**< no trailing spaces, empty  */
    char     dstar_ur[9];              /**< outside a D-STAR call      */
    char     dstar_rpt1[9];
    char     dstar_rpt2[9];
    char     dstar_msg[21];            /**< D-STAR slow data message   */
    char     nxdn_alias[15];           /**< NXDN talker alias heard    */
    uint8_t  dv_synced;                /**< Header or frame locked     */
    int16_t  txFreqCorr;               /**< Hz added to the TX tuning  */
}
rtxStatus_t;

/**
 * \enum bandwidth Enumeration type defining the current rtx bandwidth.
 */
enum bandwidth {
    BW_12_5 = 0, /**< 12.5kHz bandwidth */
    BW_25 = 1,   /**< 25kHz bandwidth   */
    BW_6_25 = 2  /**< 6.25kHz bandwidth, C62 only; 3 is not used */
};

/**
 * \enum opmode Enumeration type defining the current rtx operating mode.
 */
enum opmode
{
    OPMODE_NONE = 0,        /**< No opMode selected */
    OPMODE_FM   = 1,        /**< Analog FM          */
    OPMODE_DMR  = 2,        /**< DMR                */
    OPMODE_M17  = 3,        /**< M17                */
    OPMODE_TETRA = 4,       /**< TETRA (receive)    */
    OPMODE_AM    = 5,       /**< Analog AM, RX only */
    OPMODE_DSTAR = 6,       /**< D-STAR             */
    OPMODE_NXDN  = 7,       /**< NXDN conventional  */
    OPMODE_DPMR  = 8,       /**< dPMR direct mode   */
    OPMODE_YSF   = 11,      /**< C4FM / YSF         */
    OPMODE_USB   = 9,       /**< SSB USB, RX only   */
    OPMODE_LSB   = 10,      /**< SSB LSB, RX only   */
    OPMODE_AUTO  = 12,      /**< FM or digital, detected, RX only */
    OPMODE_APP   = 13,      /**< Loadable app (Menu > Apps), apps only */
                            /* 14: free (was the built-in KISS TNC) */
    OPMODE_P25   = 15       /**< P25 Phase 1 (receive) */
                            /* 16: reserved */
};

/**
 * \enum opstatus Enumeration type defining the current rtx operating status.
 */
enum opstatus {
    OFF = 0, /**< OFF          */
    RX = 1,  /**< Receiving    */
    TX = 2   /**< Transmitting */
};

/**
 * \enum pktStatus Enumeration type describing the status of a data packet.
 */
enum pktStatus {
    PKT_STATUS_IDLE,      /**< No operation in progress */
    PKT_STATUS_SUBMITTED, /**< Acquired by the rtx subsystem; descriptor
                           *   fields must not be modified by the
                           *   application layer until status transitions
                           *   to DONE or ERROR. */
    PKT_STATUS_DONE,      /**< RX/TX done */
    PKT_STATUS_ERROR,     /**< RX/TX error */
};

/**
 * Data packet descriptor
 */
struct pktDesc {
    enum pktStatus status;
    void *buffer;
    size_t size;
    ssize_t res;
};

/**
 * Initialise rtx stage.
 * @param m: pointer to the mutex protecting the shared configuration data
 * structure.
 */
void rtx_init(pthread_mutex_t *m);

/**
 * Shut down rtx stage
 */
void rtx_terminate();

/**
 * Post a new RTX configuration on the internal message queue. Data structure
 * \b must be protected by the same mutex whose pointer has been passed as a
 * parameter to rtx_init(). This driver only copies its content into the internal
 * data structure, eventual garbage collection has to be performed by caller.
 * @param cfg: pointer to a structure containing the new RTX configuration.
 */
void rtx_configure(const rtxStatus_t *cfg);

/**
 * Change only the TX lockout and the PTT gate, without a new RTX
 * configuration: the receiver goes on as it is. A menu opened or closed
 * changes nothing else, and a full configuration made the receivers
 * start again, which could lose a call in progress (digital frame
 * sync).
 *
 * @param txDisable: hard TX lockout.
 * @param pttDisable: PTT/voice TX gate.
 */
void rtx_setTxGate(bool txDisable, bool pttDisable);

/**
 * Obtain a read-only pointer to the RTX driver's internal status data
 * structure. The pointer is valid for the lifetime of the process.
 * Callers must not write through it.  No copy is made; suitable for
 * use on threads with small stacks (e.g. the embedded RTX thread).
 * @return pointer to the RTX driver's internal status data structure.
 */
const rtxStatus_t *rtx_getStatus();

/**
 * True while the transmitter is on, the end of a digital call after PTT
 * release included. Can be called from any thread.
 * @return true if transmitting.
 */
bool rtx_transmitting();

/**
 * High-level code is in charge of calling this function periodically, since it
 * contains all the RTX management functionalities.
 */
void rtx_task();

/**
 * Get current RSSI in dBm.
 * @return RSSI value in dBm.
 */
rssi_t rtx_getRssi();

/** Raw RSSI readings kept after a configuration is applied. */
#define RTX_FRESH_RSSI_MAX 32

/**
 * Raw RSSI readings taken since the last configuration was applied (a
 * new frequency or mode), oldest first, up to RTX_FRESH_RSSI_MAX.
 * Dual watch reads them to tell a quiet side at once.
 *
 * @param buf: where to copy the readings, in dBm.
 * @param max: size of buf.
 * @param since: tick at which that configuration was applied.
 * @return number of readings copied.
 */
uint8_t rtx_freshRssi(rssi_t *buf, uint8_t max, long long *since);

/**
 * Get current status of the RX squelch. This function is thread-safe and can
 * be called also from threads other than the one running the RTX task.
 * @return true if RX squelch is open.
 */
bool rtx_rxSquelchOpen();

/**
 * Auto mode handed a DMR call to the DMR receiver (the one of the DMR
 * mode): the call, its card and its voice are DMR's until it ends.
 *
 * @return true while Auto listens with the DMR receiver.
 */
bool rtx_autoDmr();

/**
 * Auto mode handed an M17 call to the M17 receiver (the one of the M17
 * mode): the call, its card and its voice are M17's until it ends.
 *
 * @return true while Auto listens with the M17 receiver.
 */
bool rtx_autoM17();

/**
 * Auto mode handed a P25 call to the P25 receiver (the one of the P25
 * mode): the call, its card and its voice are P25's until it ends.
 *
 * @return true while Auto listens with the P25 receiver.
 */
bool rtx_autoP25();

/**
 * Submit a packet reception request.
 *
 * @param packet: pointer to packet descriptor.
 * @return zero on success a negative error code otherwise.
 */
int rtx_addPacketRx(struct pktDesc *packet);

/**
 * Submit a packet transmission request.
 *
 * @param packet: pointer to packet descriptor.
 * @return zero on success a negative error code otherwise.
 */
int rtx_addPacketTx(struct pktDesc *packet);

#ifdef __cplusplus
}
#endif

#endif /* RTX_H */
