/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DV_LINK_H
#define DV_LINK_H

#include "rtx/rtx.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum dv_kind
{
    DV_KIND_DSTAR = 0,
    DV_KIND_NXDN,
    DV_KIND_DPMR,
    DV_KIND_YSF,
    DV_KIND_DMR,
    DV_KIND_AUTO,
    DV_KIND_P25     /**< Transmit only: OpMode_P25 receives */
};

/**
 * \brief Drop receive state. sym_rate is 4800 bit/s for D-STAR and the
 * 4FSK symbol rate for NXDN and dPMR.
 */
void dv_link_reset(int kind, int sym_rate);

/**
 * \brief Sample rate of the flat discriminator for this mode.
 */
int dv_link_sample_rate(int kind);

/**
 * \brief Sample rate of the transmit stream for this mode.
 */
int dv_link_tx_sample_rate(int kind);

/**
 * \brief Feed discriminator samples. Updates dv_rx and dv_synced.
 */
void dv_link_rx(const int16_t *samples, size_t n, rtxStatus_t *status);

/**
 * \brief Look for P25 in Auto mode, on the 48 kHz discriminator samples.
 *
 * To be called before dv_link_rx() with the 8 kHz samples of the same
 * time. Does nothing in the other modes.
 *
 * @param samples: discriminator samples at 48 kHz.
 * @param n: number of samples.
 */
void dv_link_auto_p25(const int16_t *samples, size_t n);

/**
 * \brief Build the next transmit chunk at the mode sample rate.
 *
 * The first call of a PTT sends the header. Later calls send one voice
 * frame. mic is 8 kHz, or NULL for silence. Returns 0 when out is too
 * small or there is nothing to send.
 */
size_t dv_link_tx(const int16_t *mic, int16_t *out, size_t cap,
                  rtxStatus_t *status);

/**
 * \brief Encode one voice slot while a transmit half is going out.
 *
 * NXDN needs four slots per superframe. Doing them all when the
 * buffer is empty opens a hole and the other radio drops the call
 * after the RAN. Returns non-zero when a slot was encoded.
 */
int dv_link_prime(rtxStatus_t *status);

/**
 * \brief One vocoder step: decode a queued slot, or encode one.
 *
 * Called on the RTX thread while the other DMA half is still playing.
 */
int dv_link_work(rtxStatus_t *status);

/**
 * \brief The transmit chunk was fully handed to the codec.
 */
void dv_link_after_tx(int drained);

/**
 * \brief Keep one 20 ms microphone frame for the NXDN voice queue.
 *
 * Other modes ignore it. NXDN sends a superframe only when four frames
 * are waiting, so the modulator is not starved between them.
 */
void dv_link_push_mic(const int16_t *mic);

/**
 * \brief PTT was released. NXDN still owes one end-of-call frame.
 */
void dv_link_end(void);

/**
 * \brief Non-zero when dv_link_tx has nothing left after dv_link_end().
 */
int dv_link_finished(void);

/**
 * \brief How the next DMR call through a repeater starts (TX and RX
 * frequencies differ); taken by that call only.
 *
 * @param wake: open with the BS_Dwn_Act CSBKs that wake the repeater.
 * @param wake_only: send them and nothing else (the call is then ended).
 * @param aligned: put the first burst on the wanted slot of the downlink.
 * @param sync_ms: getTick() time of a downlink sync of the wanted slot.
 * @param offset_ms: transmit plus receive delay, Settings "Rpt timing".
 * @param gate: with aligned, the amplifier off between the bursts
 * (Settings "TS gate"): 0 never, else 1 + the delay in ms from the
 * transmit stream to the air. See dv_link_dmr_gate().
 */
void dv_link_dmr_plan(int wake, int wake_only, int aligned, long long sync_ms,
                      int offset_ms, int gate);

/**
 * \brief Where the bursts of a DMR call timed on a repeater are in the
 * transmit stream, to key the amplifier on them only.
 *
 * @param first: sample of the stream (from the first one dv_link_tx
 * gave) where the amplifier first goes on: the first burst, its slot's
 * guard before it and the delay to the air.
 * @param period: samples from one burst to the next.
 * @param len: samples the amplifier stays on, the whole slot.
 * @return non-zero while such a call, planned with gate, is on.
 */
int dv_link_dmr_gate(uint32_t *first, uint32_t *period, uint32_t *len);

/**
 * \brief After the last frame: the samples the modulator still holds
 * (its pulse looks a few symbols ahead), so the end-of-call frame goes
 * out whole. 0 for the modes without such a modulator (D-STAR).
 *
 * @param out: where to write them, at least 64 samples.
 * @param cap: room in out.
 * @return the number of samples written.
 */
size_t dv_link_tx_flush(int16_t *out, size_t cap);

/**
 * \brief NXDN counters since the last call, then cleared: voice
 * superframes received, received slots dropped, superframes sent and
 * superframes sent as silence because the encoder was behind.
 */
void dv_link_stats(unsigned *rx_sf, unsigned *rx_drop,
                   unsigned *tx_sf, unsigned *tx_sil);

int dv_link_synced(void);

/**
 * Locked on a call the channel takes: not C4FM of another DG-ID (an
 * NXDN frame of another RAN never locks).
 */
int dv_link_wanted(void);

/* NXDN debug log entries: kind, LICH byte, then up to 14 data bytes. */
#define DV_NXDN_DIAG_LEN        16
#define DV_NXDN_DIAG_SACCH      0   /* superframe message, 9 bytes */
#define DV_NXDN_DIAG_FACCH1     1   /* FACCH1 message, 10 bytes */
#define DV_NXDN_DIAG_FACCH1_BAD 2   /* FACCH1 CRC failed: raw bits */
#define DV_NXDN_DIAG_SACCH_NS   3   /* structure + 18-bit SACCH part */
#define DV_NXDN_DIAG_UDCH       4   /* UDCH frame: raw bits */

/**
 * Pop one NXDN entry for a debug log read outside the audio path.
 *
 * @param out: kind, LICH, data (see DV_NXDN_DIAG_*).
 * @param lost: if not NULL, entries dropped since the last call.
 * @return 1 when an entry was popped, 0 when none is waiting.
 */
int dv_link_nxdn_diag(uint8_t out[DV_NXDN_DIAG_LEN], unsigned *lost);

/**
 * \brief Take one decoded 20 ms PCM frame, if the vocoder produced one.
 *
 * @return 0 on success.
 */
int dv_link_take_pcm(int16_t *pcm);

#ifdef __cplusplus
}
#endif

#endif /* DV_LINK_H */
