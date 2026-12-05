/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/dv_link.h"
#include "protocols/DPMR/dpmr.h"
#include "protocols/DSTAR/dstar.h"
#include "protocols/NXDN/nxdn.h"
#include "protocols/dv/fsk4.h"
#include "protocols/dv/gmsk.h"
#include "protocols/mbe_codec.h"
#include "interfaces/delays.h"
#include <stdio.h>
#include <string.h>

#define RX_CAP 8192

static int      kind;
static int      sym_rate;
static int16_t  rx[RX_CAP];
static size_t   rx_n;
static int      locked;
static size_t   cursor;
static int      header_sent;
static int      nxdn_part;
static uint16_t nxdn_src_rx;
static uint16_t nxdn_dst_rx;
static int16_t  pcm[MBE_PCM];
static int      have_pcm;
static uint8_t  slow[10][3];
static unsigned slow_n;
static unsigned voice_n;
static unsigned dstar_n;
static int rx_invert;
static long long meta_tick;
static const uint8_t dstar_fs[DSTAR_FS_BITS] = {
    1, 1, 1, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0
};

static void remember(rtxStatus_t *status, const char *text)
{
    memset(status->dv_rx, 0, sizeof(status->dv_rx));
    if (text != NULL)
        sniprintf(status->dv_rx, sizeof(status->dv_rx), "%s", text);
    status->dv_synced = 1;
    meta_tick = getTick();
}

static void call_text(char *dst, size_t cap, const char *a, const char *b)
{
    char left[9];
    char right[9];
    size_t i;

    memset(left, 0, sizeof(left));
    memset(right, 0, sizeof(right));
    for (i = 0; i < 8 && a[i] != '\0' && a[i] != ' '; i++)
        left[i] = a[i];
    for (i = 0; i < 8 && b[i] != '\0' && b[i] != ' '; i++)
        right[i] = b[i];
    sniprintf(dst, cap, "%s > %s", left, right);
}

static void drop_front(size_t n)
{
    if (n > rx_n)
        n = rx_n;
    memmove(rx, rx + n, (rx_n - n) * sizeof(int16_t));
    rx_n -= n;
    if (cursor >= n)
        cursor -= n;
    else
        cursor = 0;
}

static void __attribute__((unused))
take_voice(int mbe_kind, const uint8_t *bits)
{
    if (!mbe_available())
        return;
    if (mbe_decode(mbe_kind, bits, pcm) == 0)
        have_pcm = 1;
}

static int pull_dstar(rtxStatus_t *status)
{
    uint8_t sync[DSTAR_SYNC_BITS];
    uint8_t bits[DSTAR_SYNC_BITS + DSTAR_HDR_BITS];
    size_t sync_n;
    size_t total;
    int at;

    sync_n = dstar_sync_bits(sync);
    total = sync_n + DSTAR_HDR_BITS;
    at = gmsk_sync(rx, rx_n, sync, sync_n);
    if (at < 0)
        return 0;
    /*
     * The bit centres, not the filter tail. A following voice frame
     * holds the tail; requiring it here dropped headers that were
     * already complete in the buffer.
     */
    if ((size_t) at + gmsk_bit_center(total - 1) >= rx_n)
        return 0;
    if (gmsk_demod(rx + at, rx_n - (size_t) at, bits, total) != total)
        return 0;
    rx_invert = gmsk_sync_inverted();
    if (rx_invert) {
        size_t i;

        for (i = 0; i < total; i++)
            bits[i] ^= 1;
    }
    {
        dstar_header_t hdr;
        char text[21];

        if (dstar_header_decode(bits + sync_n, &hdr) != 0) {
            drop_front((size_t) at + (GMSK_RATE / GMSK_BPS));
            return 0;
        }
        call_text(text, sizeof(text), hdr.my, hdr.ur);
        remember(status, text);
        cursor = (size_t) at + gmsk_bit_center(total);
        locked = 1;
        slow_n = 0;
    }
    return 1;
}

static uint8_t voice_acc[96];

static void dstar_voice_bit(rtxStatus_t *status)
{
    uint8_t voice[9];
    unsigned i;

    if (cursor >= rx_n)
        return;
    {
        int bit = (rx[cursor] >= 0) ? 1 : 0;

        if (rx_invert)
            bit ^= 1;
        voice_acc[voice_n++] = (uint8_t) bit;
    }
    cursor += GMSK_RATE / GMSK_BPS;
    if (voice_n < 96)
        return;
    voice_n = 0;

    memset(voice, 0, sizeof(voice));
    for (i = 0; i < 72; i++) {
        if (voice_acc[i])
            voice[i >> 3] = (uint8_t) (voice[i >> 3] |
                (uint8_t) (0x80u >> (i & 7)));
    }
    /*
     * Voice decode is intentionally not run here. The slow-data text
     * is metadata; it must not replace the callsign already shown.
     */
    if (slow_n < 10) {
        slow[slow_n][0] = 0;
        slow[slow_n][1] = 0;
        slow[slow_n][2] = 0;
        for (i = 0; i < 24; i++) {
            if (voice_acc[72 + i])
                slow[slow_n][i >> 3] = (uint8_t)
                    (slow[slow_n][i >> 3] | (uint8_t) (0x80u >> (i & 7)));
        }
        slow_n++;
        if (slow_n == 10) {
            char msg[20];

            if (dstar_slow_decode((const uint8_t (*)[3]) slow, msg) == 0
                && status->dv_rx[0] == '\0') {
                char show[21];

                memcpy(show, msg, 20);
                show[20] = '\0';
                remember(status, show);
            }
            slow_n = 0;
        }
    }
}

static int pull_nxdn(rtxStatus_t *status)
{
    uint8_t sync[10];
    uint8_t dibits[192];
    uint8_t packed[48];
    nxdn_frame_t frame;
    int sps = fsk4_sps(sym_rate);
    int at;
    char text[21];
    unsigned i;

    if (sps == 0)
        return 0;
    nxdn_sync_dibits(sync);
    at = fsk4_sync(rx, rx_n, sym_rate, sync, 10);
    if (at < 0)
        return 0;
    if ((size_t) at + 192u * (size_t) sps > rx_n)
        return 0;
    if (fsk4_demod(rx + at, 192u * (size_t) sps, sym_rate, dibits, 192) != 192)
        return 0;
    if (fsk4_sync_inverted()) {
        for (i = 0; i < 192; i++)
            dibits[i] = (uint8_t) (dibits[i] ^ 2);
    }
    nxdn_pn_dibits(dibits);
    nxdn_dibits_to_bits(dibits, packed);
    if (nxdn_frame_decode(packed, &frame) != 0) {
        drop_front((size_t) at + (size_t) sps);
        return 0;
    }

    if (frame.structure == 0) {
        nxdn_dst_rx = 0;
        for (i = 0; i < 16; i++) {
            if (frame.payload[i >> 3] & (uint8_t) (0x80u >> (i & 7)))
                nxdn_dst_rx = (uint16_t) ((nxdn_dst_rx << 1) | 1);
            else
                nxdn_dst_rx = (uint16_t) (nxdn_dst_rx << 1);
        }
    } else {
        nxdn_src_rx = 0;
        for (i = 0; i < 16; i++) {
            if (frame.payload[i >> 3] & (uint8_t) (0x80u >> (i & 7)))
                nxdn_src_rx = (uint16_t) ((nxdn_src_rx << 1) | 1);
            else
                nxdn_src_rx = (uint16_t) (nxdn_src_rx << 1);
        }
    }
    sniprintf(text, sizeof(text), "%u>%u r%u",
             nxdn_src_rx, nxdn_dst_rx, frame.ran);
    remember(status, text);
    drop_front((size_t) at + 192u * (size_t) sps);
    locked = 1;
    return 1;
}

static int pull_dpmr(rtxStatus_t *status)
{
    uint8_t sync[24];
    uint8_t dibits[96];
    uint8_t packed[24];
    dpmr_frame_t frame;
    int sps = fsk4_sps(sym_rate);
    int at;
    char text[21];

    if (sps == 0)
        return 0;
    dpmr_sync_dibits(sync);
    at = fsk4_sync(rx, rx_n, sym_rate, sync, 24);
    if (at < 0)
        return 0;
    if ((size_t) at + 96u * (size_t) sps > rx_n)
        return 0;
    if (fsk4_demod(rx + at, 96u * (size_t) sps, sym_rate, dibits, 96) != 96)
        return 0;
    if (fsk4_sync_inverted()) {
        unsigned i;

        for (i = 0; i < 96; i++)
            dibits[i] = (uint8_t) (dibits[i] ^ 2);
    }
    dpmr_dibits_to_bits(dibits, packed);
    if (dpmr_frame_decode(packed, &frame) != 0) {
        drop_front((size_t) at + (size_t) sps);
        return 0;
    }
    sniprintf(text, sizeof(text), "%u>%u",
             (unsigned) (frame.own & 0xffffffu),
             (unsigned) (frame.called & 0xffffffu));
    remember(status, text);
    drop_front((size_t) at + 96u * (size_t) sps);
    locked = 1;
    return 1;
}

void dv_link_reset(int new_kind, int rate)
{
    kind = new_kind;
    sym_rate = rate;
    rx_n = 0;
    locked = 0;
    cursor = 0;
    header_sent = 0;
    nxdn_part = 0;
    nxdn_src_rx = 0;
    nxdn_dst_rx = 0;
    have_pcm = 0;
    slow_n = 0;
    voice_n = 0;
    dstar_n = 0;
    rx_invert = 0;
    meta_tick = 0;
    gmsk_tx_reset();
    fsk4_tx_reset();
}

void dv_link_rx(const int16_t *samples, size_t n, rtxStatus_t *status)
{
    size_t guard = 0;

    if (samples == NULL || status == NULL || n == 0)
        return;

    /*
     * Drop the callsign about a second after the last good frame so
     * the frequency comes back. Voice decode is not part of this path.
     */
    if (status->dv_synced && meta_tick != 0
        && getTick() - meta_tick > 1500) {
        status->dv_synced = 0;
        locked = 0;
    }

    while (n > 0) {
        size_t room = RX_CAP - rx_n;
        size_t take = n < room ? n : room;

        if (take == 0) {
            drop_front(RX_CAP / 2);
            locked = 0;
            continue;
        }
        memcpy(rx + rx_n, samples, take * sizeof(int16_t));
        rx_n += take;
        samples += take;
        n -= take;
    }

    /*
     * A D-STAR header is about 7100 samples and an NXDN 6.25 kHz
     * frame about 3840. Dropping below that removes the payload
     * that follows the sync word, so nothing can lock. The search
     * still steps by 4 samples.
     */
    if (!locked && rx_n > 7800)
        drop_front(rx_n - 7600);

    if (kind == DV_KIND_DSTAR) {
        if (!locked) {
            while (!locked && guard < 8 && pull_dstar(status))
                guard++;
        }
        while (locked && cursor + (GMSK_RATE / GMSK_BPS) <= rx_n)
            dstar_voice_bit(status);
        if (cursor > 2000)
            drop_front(cursor);
        return;
    }

    guard = 0;
    while (guard < 4) {
        int hit = (kind == DV_KIND_NXDN) ? pull_nxdn(status)
                                         : pull_dpmr(status);
        if (!hit)
            break;
        guard++;
    }
}

static void voice_bits(int mbe_kind, const int16_t *mic, uint8_t *bits,
                       size_t nbytes)
{
    int16_t silence[MBE_PCM];
    const int16_t *src = mic;

    memset(bits, 0, nbytes);
    if (!mbe_can_encode(mbe_kind))
        return;
    if (src == NULL) {
        memset(silence, 0, sizeof(silence));
        src = silence;
    }
    mbe_encode(mbe_kind, src, bits);
}

size_t dv_link_tx(const int16_t *mic, int16_t *out, size_t cap,
                  rtxStatus_t *status)
{
    if (out == NULL || status == NULL)
        return 0;

    if (kind == DV_KIND_DSTAR) {
        if (!header_sent) {
            static uint8_t bits[DSTAR_PRE_BITS + DSTAR_FS_BITS
                                + DSTAR_HDR_BITS];
            dstar_header_t hdr;
            size_t n = 0;
            unsigned i;

            memset(&hdr, ' ', sizeof(hdr));
            memcpy(hdr.my, status->dv.dstar_my, 8);
            memcpy(hdr.ur, status->dv.dstar_ur, 8);
            memcpy(hdr.rpt1, status->dv.dstar_rpt1, 8);
            memcpy(hdr.rpt2, status->dv.dstar_rpt2, 8);
            memcpy(hdr.sfx, status->dv.dstar_sfx, 4);
            hdr.flags[0] = 0;
            hdr.flags[1] = 0;
            hdr.flags[2] = 0;
            gmsk_tx_reset();
            dstar_n = 0;
            for (i = 0; i < DSTAR_PRE_BITS; i++)
                bits[n++] = (uint8_t) (1 - (i & 1));
            memcpy(bits + n, dstar_fs, DSTAR_FS_BITS);
            n += DSTAR_FS_BITS;
            dstar_header_encode(&hdr, bits + n);
            n += DSTAR_HDR_BITS;
            header_sent = 1;
            return gmsk_tx(bits, n, out, cap);
        }
        {
            uint8_t bits[96];
            uint8_t voice[9];
            /* First frame of each 21-frame superframe, then idle data. */
            static const uint8_t sync_data[3] = { 0x55, 0x2d, 0x16 };
            static const uint8_t idle_data[3] = { 0x66, 0x66, 0x66 };
            const uint8_t *data;
            unsigned i;

            voice_bits(MBE_DSTAR, mic, voice, sizeof(voice));
            memset(bits, 0, sizeof(bits));
            for (i = 0; i < 72; i++) {
                uint8_t mask = (uint8_t) (0x80u >> (i & 7));

                bits[i] = (voice[i >> 3] & mask) ? 1 : 0;
            }
            data = ((dstar_n % 21u) == 0) ? sync_data : idle_data;
            dstar_n++;
            for (i = 0; i < 24; i++) {
                uint8_t mask = (uint8_t) (0x80u >> (i & 7));

                bits[72 + i] = (data[i >> 3] & mask) ? 1 : 0;
            }
            return gmsk_tx(bits, 96, out, cap);
        }
    }

    if (kind == DV_KIND_NXDN) {
        nxdn_frame_t frame;
        uint8_t packed[48];
        uint8_t dibits[192];
        unsigned i;
        uint16_t id;

        memset(&frame, 0, sizeof(frame));
        frame.rfct = NXDN_RFCT_RTCH;
        frame.ran = status->dv.nxdn_ran;
        frame.structure = (uint8_t) (nxdn_part & 1);
        id = frame.structure ? status->dv.nxdn_src : status->dv.nxdn_dst;
        for (i = 0; i < 16; i++) {
            if (id & (uint16_t) (1u << (15 - i)))
                frame.payload[i >> 3] = (uint8_t)
                    (frame.payload[i >> 3] | (uint8_t) (0x80u >> (i & 7)));
        }
        nxdn_part++;
        voice_bits(MBE_PLUS, mic, frame.voice, sizeof(frame.voice));
        if (nxdn_frame_encode(&frame, packed) != 0)
            return 0;
        nxdn_bits_to_dibits(packed, dibits);
        nxdn_pn_dibits(dibits);
        return fsk4_mod(dibits, 192, sym_rate, out, cap);
    }

    {
        dpmr_frame_t frame;
        uint8_t packed[24];
        uint8_t dibits[96];

        memset(&frame, 0, sizeof(frame));
        frame.called = status->dv.dpmr_called & 0xffffffu;
        frame.own = status->dv.dpmr_own & 0xffffffu;
        voice_bits(MBE_PLUS, mic, frame.voice, sizeof(frame.voice));
        if (dpmr_frame_encode(&frame, packed) != 0)
            return 0;
        dpmr_bits_to_dibits(packed, dibits);
        return fsk4_mod(dibits, 96, sym_rate, out, cap);
    }
}

int dv_link_synced(void)
{
    return locked;
}

int dv_link_take_pcm(int16_t *dst)
{
    if (!have_pcm || dst == NULL)
        return -1;
    memcpy(dst, pcm, sizeof(pcm));
    have_pcm = 0;
    return 0;
}
