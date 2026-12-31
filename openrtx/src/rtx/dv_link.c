/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/dv_link.h"
#include "rtx/dv_auto.h"
#include "protocols/DPMR/dpmr.h"
#include "protocols/DSTAR/dstar.h"
#include "protocols/NXDN/nxdn.h"
#include "protocols/NXDN/nxdn_modem.h"
#include "protocols/NXDN/nxdn_l3.h"
#ifdef CONFIG_YSF
#include "protocols/YSF/ysf.h"
#endif
#if defined(CONFIG_YSF) || defined(CONFIG_DMR)
#include "protocols/YSF/ysf_modem.h"
#endif
#ifdef CONFIG_DMR
#include "protocols/DMR/dmr.h"
#endif
#if defined(CONFIG_P25_TX) && (defined(CONFIG_YSF) || defined(CONFIG_DMR))
/* P25 transmit: its frames (P25Tx), the IMBE encoder of C4FM VW and
 * the C4FM modem. P25 receives with its own receiver (OpMode_P25). */
#define DV_P25
#include "protocols/P25/P25Tx.h"
#endif
#if defined(CONFIG_DVAUTO) && defined(CONFIG_YSF) && defined(CONFIG_P25_RX)
/* Auto finds P25 with its own demodulator, then hands it to OpMode_P25. */
#define AUTO_P25
#include "protocols/P25/P25Coding.h"
#include "protocols/P25/P25Link.h"
#endif
#include "protocols/dv/fsk4.h"
#include "protocols/dv/gmsk.h"
#include "protocols/mbe_codec.h"
#include "core/dsp.h"
#include "core/utils.h"
#include "interfaces/delays.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define RX_CAP 8192
/* 8000 Hz / 4800 bit/s, Q16. Five samples span three bits. */
#define DS_SPS_Q16 109227
#define DS_AMP     11500

static int      kind;
static int      sym_rate;
static int16_t  rx[RX_CAP];
static size_t   rx_n;
static int      locked;
/* Locked on C4FM of another DG-ID: heard, not the channel's call */
static int      ysf_rej;
static size_t   cursor;
static size_t   dstar_scanned;
static int      header_sent;
#ifdef DV_P25
#if defined(PLATFORM_C62)
/* The transmit buffers live in PSRAM, as dv_io's (one mode at a time) */
#define P25_RAM __attribute__((section(".psram_section.mbe")))
#else
#define P25_RAM
#endif
#define P25_TX_NAC  0x293
/*
 * 1800 Hz outer, corrected as DMR_TX_GAIN and YSF_TX_GAIN (same deviation
 * word): it went out near 2840 Hz. Hotspots with an ADF7021 slice P25 at a
 * fixed level set for 1800 Hz, and read our inner symbols as outer ones.
 */
#define P25_TX_GAIN ((23000 * 256 / 2700) * 1800 / 2700 * 1944 / 3067)
static ysf_mod  p25_txm;
static P25_RAM int16_t  p25_mic[5][MBE_PCM];
static int      p25_mic_n;
static P25_RAM uint8_t  p25_hold[P25_LDU_VOICE][P25_IMBE_BITS];
static int      p25_hold_n;
static P25_RAM uint8_t  p25_ready[P25_LDU_VOICE][P25_IMBE_BITS];
static int      p25_voice_ready;
static P25_RAM uint8_t  p25_ldu[P25_LDU_VOICE][P25_IMBE_BITS];
static uint8_t  p25_silence[P25_IMBE_BITS];
static P25_RAM uint8_t  p25_sym[P25_FRAME_MAX];
static unsigned p25_sym_n;
static unsigned p25_sym_i;
static int      p25_next;    /* 1: an LDU1 comes next, 2: an LDU2 */
static int      p25_term;    /* terminator frames left to send */
static int      p25_last;    /* the last one is sent */
static int      p25_closing;
static int      p25_done;
static int p25_prime_one(void);
#endif
static int      nxdn_part;
static uint16_t nxdn_src_rx;
static uint16_t nxdn_dst_rx;
static uint8_t  nxdn_ran_rx;   /* for the Auto mode's answer */
static nxdn_l3_rx_t nx_l3;      /* IDs and alias of the call heard */

/*
 * NXDN messages for a debug log: no I/O here, a low-priority reader
 * (C62_NXDN_DIAG) pops them. Without C62_NXDN_DIAG only messages
 * other than VCALL are kept (nobody reads them); with it, everything
 * a call carries: every layer 3 message, FACCH1 halves that fail
 * their CRC, non-superframe SACCH and UDCH frames.
 */
#define NX_DIAG_N 32
static uint8_t nx_diag[NX_DIAG_N][DV_NXDN_DIAG_LEN];
static volatile uint8_t nx_diag_w;
static volatile uint8_t nx_diag_r;
static volatile uint16_t nx_diag_lost;

static uint8_t nx_lich(const nxdn_frame_t *f)
{
    return (uint8_t) (((f->rfct & 3) << 6) | ((f->fct & 3) << 4) |
                      ((f->option & 3) << 2) | ((f->direction & 1) << 1));
}

static void nx_diag_put(uint8_t kind, uint8_t lich, const uint8_t *data,
                        size_t len)
{
    uint8_t w = nx_diag_w;
    uint8_t next = (uint8_t) ((w + 1u) % NX_DIAG_N);

    if (next == nx_diag_r) {
        nx_diag_lost++;                         /* full: drop */
        return;
    }
    memset(nx_diag[w], 0, sizeof(nx_diag[w]));
    nx_diag[w][0] = kind;
    nx_diag[w][1] = lich;
    if (data != NULL)
        memcpy(nx_diag[w] + 2, data,
               len > DV_NXDN_DIAG_LEN - 2 ? DV_NXDN_DIAG_LEN - 2 : len);
    nx_diag_w = next;
}

int dv_link_nxdn_diag(uint8_t out[DV_NXDN_DIAG_LEN], unsigned *lost)
{
    uint8_t r = nx_diag_r;

    if (lost != NULL) {
        *lost = nx_diag_lost;
        nx_diag_lost = 0;
    }
    if (r == nx_diag_w)
        return 0;
    memcpy(out, nx_diag[r], DV_NXDN_DIAG_LEN);
    nx_diag_r = (uint8_t) ((r + 1u) % NX_DIAG_N);
    return 1;
}
static int16_t  pcm_q[4][MBE_PCM];
static int      pcm_n;
static int      pcm_r;
/*
 * Auto mode (receive only): every 8 kHz receiver listens until one
 * locks; that one alone runs until its call ends. With a carrier and
 * no digital call, the samples play as FM.
 */
static int      auto_on;
static int      auto_lock = -1;
static int      auto_fm;
static int      auto_hint;    /* a sync was found, frame or not */
#if defined(CONFIG_DVAUTO) && defined(CONFIG_YSF)
/*
 * M17 seen by the C4FM receiver (same 4800 symbols/s and levels): its
 * stream sync (0xFF5D, or 0x55F7 with the other FM sense) found three
 * times one frame (192 symbols) apart. The M17 mode's receiver then
 * takes the call (rtx.cpp).
 */
#define M17_FRAME_SYMBOLS 192
#define M17_SYNC_RUN      3
static uint16_t auto_m17_sr;     /* last 8 dibits */
static uint32_t auto_m17_n;      /* dibits seen */
static uint32_t auto_m17_at;     /* where the last sync ended */
static uint16_t auto_m17_word;
static int      auto_m17_run;
static int      auto_m17;        /* M17 heard */
#endif
#ifdef AUTO_P25
/*
 * P25 is looked for with the P25 mode's demodulator, on the 48 kHz
 * discriminator samples (dv_link_auto_p25()): its frame sync, then a
 * network ID that decodes, read as C4FM and as LSM (simulcast), twice
 * with the same NAC within two seconds. OpMode_P25 then takes the call
 * (rtx.cpp). The 8 kHz samples the other modes use fold the
 * discriminator's noise into the signal: P25 was lost on them below
 * about 17 dB of carrier to noise, and always when simulcast.
 */
#define P25_AUTO_RUN    2
#define P25_AUTO_WINDOW (2 * P25_DEMOD_IN_RATE)
#if defined(PLATFORM_C62)
static struct p25Demod auto_p25_rxm
    __attribute__((section(".psram_section.mbe")));
#else
static struct p25Demod auto_p25_rxm;
#endif
static int8_t   auto_p25_sym[P25_NID_END + 1]; /* sync and NID symbols */
static uint32_t auto_p25_n;        /* 48 kHz samples seen */
static uint32_t auto_p25_at;       /* ... at the last NID */
static int      auto_p25_run;
static uint16_t auto_p25_nac;
static int      auto_p25;          /* P25 heard */
static int      auto_p25_hint;     /* a NID decoded: FM waits */
/* Since the last console line */
static unsigned auto_p25_syncs;
static unsigned auto_p25_nids;
#endif
/*
 * Encoded transmit slots, oldest first. The encoder keeps adding while
 * a superframe goes out, so it has the whole call to keep up, not 80
 * ms per superframe. Four of them make a superframe at send time.
 */
#define NX_TX_RING 12
static uint8_t  nxdn_txq[NX_TX_RING][9];
static int      nxdn_txq_r;
static int      nxdn_txq_n;
static int      nxdn_hdr_left;
static int      nxdn_closing;
static int      nxdn_rel_sent;
/*
 * Received voice slots waiting for the decoder, oldest first. A new
 * superframe is appended. It used to be dropped whole when the four
 * slots before it were not all decoded yet, which happened as soon as
 * the decoder was fast enough to fill the speaker queue: 80 ms holes.
 */
#define NX_RX_RING 12
static uint8_t  nxdn_pend[NX_RX_RING][9];
static int      nxdn_pend_n;
static int      nxdn_pend_r;
#define NX_MIC_RING 8
static int16_t  nxdn_mic[NX_MIC_RING][160];
static int      nxdn_mic_n;
static uint8_t  slow[2][3];
static unsigned slow_n;
static unsigned dstar_n;
static uint8_t  dstar_tx_bits[DSTAR_PRE_BITS + DSTAR_FS_BITS
                              + DSTAR_HDR_BITS];
static size_t   dstar_tx_n;
static size_t   dstar_tx_i;
static int32_t  ds_hist[5];
static int      ds_err;
static int32_t  ds_adj;
static int64_t  ds_clk;
static uint32_t ds_samp;
static int32_t  ds_dc;
static int      ds_prev;
static int      ds_have_prev;
static int16_t  ds_ring[64];
static uint8_t  ds_bits[1280];
static size_t   ds_bn;
static int      ds_in_voice;
/*
 * Received D-STAR voice frames waiting for the decoder. The frames
 * are cut from the bit stream as soon as they arrive; decoding one
 * takes about a frame's time, so it runs one at a time from
 * dv_link_work (and once per received block), as for NXDN. Decoding
 * them inline let the bits pile up behind the decoder until the
 * buffer dropped 256 of them: a cut about every half second.
 */
#define DS_RX_RING 12
static uint8_t  ds_pend[DS_RX_RING][9];
static int      ds_pend_n;
static int      ds_pend_r;
static int      ds_pol;
static char     ds_rpt1_rx[8];  /* last header, for the Auto mode */
static char     ds_rpt2_rx[8];
static int      ds_hdr_rx;
static unsigned ds_fr;
static uint8_t  dstar_primed[96];
static int      dstar_ready;
/*
 * D-STAR voice: the encoder thread turns microphone frames into
 * 72-bit AMBE frames (air order, MSB first in each byte); the 48 kHz
 * transmit side takes one per 20 ms frame, or coded silence.
 */
#define DS_MIC_RING 3
#define DS_TXQ      3
static int16_t  dstar_mic[DS_MIC_RING][MBE_PCM];
static int      dstar_mic_n;
static uint8_t  dstar_txq[DS_TXQ][9];
static int      dstar_txq_r;
static int      dstar_txq_n;
static int      dstar_closing;
static int      dstar_done;
/* Counters for the console report, see dv_link_stats(). */
static unsigned st_rx_sf;
static unsigned st_rx_drop;
static unsigned st_tx_sf;
static unsigned st_tx_sil;
static int      nxdn_hdr_done;
/*
 * The voice encoder may run on its own thread (see dv_io.c): it takes
 * 20 to 100 ms per slot here, more than one 20 ms DMA half. This lock
 * covers the microphone queue, the built slots and the superframe
 * state. It is never held across an encode, so the transmit fill
 * never waits for the vocoder. enc_gen changes on every reset, so a
 * slot encoded before a reset is dropped.
 */
static pthread_mutex_t enc_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned enc_gen;
/*
 * dPMR transmit (ETSI TS 102 658): the encoder thread turns microphone
 * frames into AMBE+2 frames (DMR bit layout) in dpmr_txq; each 80 ms
 * payload frame takes four of them, or coded silence. 2400 symbols/s
 * through the NXDN 6.25 kHz modulator at 8 kHz: same symbol rate,
 * deviation (+-1050 / +-350 Hz) and root-raised cosine 0.2 shaping.
 */
#define DPMR_MIC_RING 5
#define DPMR_TXQ      8
/* Preamble bits: the 72 of the standard plus 72 while the PA rises */
#define DPMR_PREAMBLE 144
static int16_t  dpmr_mic[DPMR_MIC_RING][MBE_PCM];
static int      dpmr_mic_n;
static uint8_t  dpmr_txq[DPMR_TXQ][9];
static int      dpmr_txq_r;
static int      dpmr_txq_n;
static unsigned dpmr_fn;        /* next payload frame, 0..3 */
static int      dpmr_hdr_done;
static int      dpmr_closing;
static int      dpmr_done;
static nxdn_mod dpmr_txm;
static int rx_invert;
static long long meta_tick;
static nxdn_mod nx_tx;
static nxdn_demod nx_rxm;
static uint8_t nx_db[640];
static size_t nx_dn;
static int nx_soft;
/*
 * Symbols since the last good frame. The demodulators stop their onset
 * check once a frame decodes; past this much silence they get it back,
 * so the next call is acquired again (300 ms of symbols).
 */
#define NX_REACQ_SYMBOLS  720
#define YSF_REACQ_SYMBOLS 1440
static uint32_t nx_quiet;
#if defined(CONFIG_YSF) || defined(CONFIG_DMR)
/*
 * NXDN 12.5 kHz (9600 bit/s, EHR voice): the same 192-symbol frames as
 * 6.25 kHz at 4800 symbols/s, so a 40 ms frame. Symbols use the C4FM
 * modem (RRC 0.2, same dibit map) at +-2400 Hz outer deviation. The
 * frame layer, the vocoder and the 6.25 kHz code are shared, untouched.
 * Voice needs one frame in two: the others repeat the call (VCALL).
 */
#define DV_NX96
/* Corrected as YSF_TX_GAIN: same deviation word */
#define NX96_TX_GAIN ((23000 * 256 / 2700) * 2400 / 2700 * 1944 / 3067)
#define NX96_REACQ_SYMBOLS 1440
static ysf_demod nx96_rxm;
static ysf_mod nx96_txm;
static int nx96_phase;
#endif
static int nx96;
#ifdef CONFIG_YSF
static ysf_mod ysf_txm;
/*
 * radio_C62 sends C4FM at deviation word 0x1633, where 23000 counts were
 * taken for 2700 Hz, the wide outer symbol. IQ captures of the C62 in
 * narrow (22/12/2026) read 2120 Hz for 1350: 1.57 times too much, as DMR
 * with the same word (3067 Hz for 1944). Wide went out near 4250 Hz, too
 * wide for a hotspot's receive filter. Same correction as DMR_TX_GAIN.
 * Narrow halves the gain.
 */
#define YSF_TX_GAIN ((23000 * 256 / 2700) * 1944 / 3067)
static ysf_demod ysf_rxm;
static uint32_t ysf_quiet;
static uint8_t ysf_db[960];
static uint8_t ysf_inv;  /* 2 when the received symbols are negated */
/* Per-call receive diagnostics, printed when the call ends. */
static unsigned ysf_d_ok, ysf_d_fich, ysf_d_dgid, ysf_d_voice;
static uint8_t  ysf_d_dt, ysf_d_fn, ysf_d_ft, ysf_d_sc;
static size_t ysf_dn;
static uint8_t ysf_slot[8][18];  /* VD-1 9, DN 7, VW 18 bytes */
static uint8_t ysf_slot_kind[8];
static int ysf_slot_n;
static int ysf_slot_r;
/*
 * Voice blocks wait in a queue, encoded from the first microphone block:
 * the two headers (200 ms) give it a lead of about 80 ms. With a single
 * frame of five blocks, encoded only once the previous one had left, the
 * fifth block (15 to 18 ms of encoding) came after the next frame had to
 * be made, and coded silence went out instead, up to every other frame
 * (IQ captures of 22/12/2026: 1 frame in 5 in mid-speech).
 */
#define YSF_MIC_RING 10
#define YSF_TXQ      15
static int16_t ysf_mic[YSF_MIC_RING][160];
static int ysf_mic_n;
static int ysf_closing;
static int ysf_done;    /* terminator frames sent */
static int ysf_quieted; /* the silent frame before them is sent */
/*
 * Two terminator frames. digiham (OpenWebRX) keeps playing the frames
 * that follow as voice of the last decoded FICH for up to 12 frames
 * (1.2 s) after the carrier is gone, unless it decoded a terminator
 * FICH: the last frame on the air, the one most exposed to the
 * transmitter switching off. A second one makes that much less likely.
 */
#define YSF_TC_FRAMES 2
static uint8_t ysf_fn;
static int ysf_narrow_applied;
/* Five voice blocks: DN 13 bytes, V/D-1 9, VW 18 (IMBE 144 bits). */
static uint8_t ysf_txq[YSF_TXQ][18];
static int ysf_txq_r;
static int ysf_txq_n;
static int ysf_hdr_done;
static int ysf_hdr_left;
static char ysf_who[11];
/* VW coded silence: the IMBE encode of zeros, made with the encoder. */
static uint8_t ysf_vw_sil[18];

/*
 * The IMBE encoder takes too long to create at PTT (a create while
 * transmitting hung the radio in D-STAR): made when C4FM or Auto is
 * set, with the silence frame.
 */
static void ysf_vw_prepare(void)
{
    static int done;
    int16_t z[160];

    /* One try: a failed create is not repeated at every reset. */
    if (done)
        return;
    done = 1;
    if (mbe_prepare_imbe_vw() != 0)
        return;
    memset(z, 0, sizeof(z));
    mbe_encode_imbe_vw(z, ysf_vw_sil);
}
#endif
static const uint8_t dstar_fs[DSTAR_FS_BITS] = {
    1, 1, 1, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0
};

static void remember(rtxStatus_t *status, const char *text)
{
    /*
     * Rewriting the same call every frame made the UI flicker and
     * kept the banner up after the carrier ended. Only change the
     * string when it changes; always refresh the timeout.
     */
    if (text != NULL && text[0] != '\0') {
        if (strncmp(status->dv_rx, text, sizeof(status->dv_rx)) != 0) {
            memset(status->dv_rx, 0, sizeof(status->dv_rx));
            sniprintf(status->dv_rx, sizeof(status->dv_rx), "%s",
                      text);
        }
        status->dv_synced = 1;
        meta_tick = getTick();
    }
}

/* End of call: the D-STAR header fields go with the call text. */
static void dstar_clear_fields(rtxStatus_t *status)
{
    status->dstar_my[0] = '\0';
    status->dstar_sfx[0] = '\0';
    status->dstar_ur[0] = '\0';
    status->dstar_rpt1[0] = '\0';
    status->dstar_rpt2[0] = '\0';
    status->dstar_msg[0] = '\0';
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
    if (dstar_scanned >= n)
        dstar_scanned -= n;
    else
        dstar_scanned = 0;
}

static void take_voice(int mbe_kind, const uint8_t *bits)
{
    int16_t *dst;

    if (!mbe_available() || pcm_n >= 4)
        return;
    dst = pcm_q[(pcm_r + pcm_n) & 3];
    if (mbe_decode(mbe_kind, bits, dst) == 0) {
        pcm_n++;
    }
}

static const int16_t ds_tap[5] = { 16, 64, 96, 64, 16 };

static int ds_bit(size_t i)
{
    int b = ds_bits[i] ? 1 : 0;

    if (ds_pol)
        b ^= 1;
    return b;
}

static void ds_drop(size_t n)
{
    if (n > ds_bn)
        n = ds_bn;
    if (n == 0)
        return;
    memmove(ds_bits, ds_bits + n, ds_bn - n);
    ds_bn -= n;
}

/*
 * Voice frame alignment. Frame bits are read DS_LAG bits into ds_bits
 * so the data sync can be looked for up to DS_LAG bits on either side
 * of where it is expected: the bit clock slips a bit now and then.
 */
#define DS_LAG 2
/* Data sync 55 2d 16, sent LSB first */
static const uint8_t ds_dsync[24] = {
    1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 0,
    0, 1, 1, 0, 1, 0, 0, 0
};
static int      ds_off;      /* -DS_LAG..DS_LAG: current alignment */
static unsigned ds_missed;   /* sync frames missed in a row */

/* Bit errors between the data sync and the 24 bits at pos (polarity applied). */
static int ds_dsync_err(size_t pos)
{
    int err = 0;
    unsigned i;

    for (i = 0; i < 24; i++)
        if (((ds_bits[pos + i] ? 1 : 0) ^ ds_pol) != ds_dsync[i])
            err++;
    return err;
}

/* Idle bits after the D-STAR end sync, to empty the GMSK filter */
#define DSTAR_EOT_FLUSH_BITS 16

/*
 * D-STAR transmit, 48 kHz GMSK. Not inverted: dsd-fme shows the
 * hotspot's own transmission as "-DSTAR", the same sense the C62
 * sends (an inverted test made dsd-fme read "+DSTAR" and the hotspot
 * still ignored it; the cause was the RPT1 padding).
 */
static size_t ds_gmsk_tx(const uint8_t *bits, size_t nbits, int16_t *out,
                         size_t cap)
{
    return gmsk_tx(bits, nbits, out, cap);
}

/*
 * Repeater callsigns: the module letter goes in the 8th position
 * ("F4ALT  B"). Typed as "F4ALT B" it landed 7th and MMDVMHost
 * dropped the header as "for wrong repeater".
 */
static void dstar_fix_module(char f[8])
{
    char call[8];
    char mod = 0;
    int n = 0;
    int i = 0;

    while (i < 8 && f[i] > ' ' && n < 7)
        call[n++] = f[i++];
    while (i < 8 && (f[i] == ' ' || f[i] == '\0'))
        i++;
    if (i < 8 && f[i] > ' ') {
        mod = f[i++];
        while (i < 8 && (f[i] == ' ' || f[i] == '\0'))
            i++;
        if (i < 8)
            return;     /* something else: leave it as typed */
    }
    if (n == 0 || mod == 0 || memcmp(f, "DIRECT", 6) == 0)
        return;
    memset(f, ' ', 8);
    memcpy(f, call, (size_t) n);
    f[7] = mod;
}

static size_t dstar8_tx(const uint8_t *bits, size_t nbits,
                        int16_t *out, size_t cap)
{
    size_t w = 0;
    size_t i;

    for (i = 0; i < nbits && w < cap; i++) {
        int32_t nrz = bits[i] ? DS_AMP : -DS_AMP;

        ds_err += 5;
        while (ds_err >= 3 && w < cap) {
            int32_t acc = 0;
            int t;

            ds_err -= 3;
            for (t = 4; t > 0; t--)
                ds_hist[t] = ds_hist[t - 1];
            ds_hist[0] = nrz;
            for (t = 0; t < 5; t++)
                acc += ds_hist[t] * (int32_t) ds_tap[t];
            acc >>= 8;
            if (acc > 32767)
                acc = 32767;
            if (acc < -32767)
                acc = -32767;
            out[w++] = (int16_t) acc;
        }
    }
    return w;
}

/*
 * D-STAR receive at 8 kHz: 1.67 samples per bit. Each bit is the
 * signal interpolated at the bit centre (a 3-sample sum spanned 1.8
 * bits and let the neighbours flip it: about 7 % bit errors on a clean
 * loopback, enough to fail most headers). The clock follows the zero
 * crossings, located between samples by interpolation too; the offset
 * (the frequency error) is tracked slowly so runs of equal bits do not
 * pull it.
 */
static void dstar8_push(const int16_t *in, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        int32_t s = (int32_t) in[i] << 4;
        int32_t ac;

        ds_dc += (s - ds_dc) >> 8;
        ac = (s - ds_dc) >> 4;
        if (ac > 32767)
            ac = 32767;
        if (ac < -32767)
            ac = -32767;
        ds_ring[ds_samp & 63] = (int16_t) ac;
        if (ds_have_prev && ((ac >= 0) != (ds_prev >= 0)) && ac != ds_prev) {
            /* Crossing time, Q16 samples: between samp-1 and samp. */
            int64_t frac = ((int64_t) ds_prev << 16) / (ds_prev - ac);
            int64_t tc = ((int64_t) (ds_samp - 1) << 16) + frac;
            /* The bit boundary before the next centre is half a bit earlier. */
            int64_t err = tc - (ds_clk - DS_SPS_Q16 / 2);

            err %= DS_SPS_Q16;
            if (err > DS_SPS_Q16 / 2)
                err -= DS_SPS_Q16;
            else if (err < -(DS_SPS_Q16 / 2))
                err += DS_SPS_Q16;
            ds_clk += err >> 3;
            ds_adj += (int32_t) (err >> 8);
            if (ds_adj > DS_SPS_Q16 / 64)
                ds_adj = DS_SPS_Q16 / 64;
            if (ds_adj < -(DS_SPS_Q16 / 64))
                ds_adj = -(DS_SPS_Q16 / 64);
        }
        ds_prev = (int) ac;
        ds_have_prev = 1;
        ds_samp++;
        if (ds_bn + 8 >= sizeof(ds_bits))
            ds_drop(256);
        /* Bits whose centre now has a sample on each side. */
        while (ds_bn < sizeof(ds_bits)) {
            uint32_t c = (uint32_t) (ds_clk >> 16);
            int32_t f = (int32_t) (ds_clk & 0xffff);
            int32_t v;

            if (ds_clk < 0 || c + 1 >= ds_samp) {
                if (ds_clk < 0)
                    ds_clk = (int64_t) ds_samp << 16;
                break;
            }
            if (ds_samp - c > 60) {
                /* Fell behind the ring: restart the clock here. */
                ds_clk = (int64_t) (ds_samp - 1) << 16;
                continue;
            }
            v = (int32_t) (((int64_t) ds_ring[c & 63] * (65536 - f) +
                            (int64_t) ds_ring[(c + 1) & 63] * f) >> 16);
            ds_bits[ds_bn++] = (uint8_t) (v >= 0);
            ds_clk += (int64_t) DS_SPS_Q16 + ds_adj;
        }
    }
}

/* Slow data descrambler (first three bytes of the D-STAR scrambler) */
static const uint8_t dstar_slow_scr[3] = { 0x70, 0x4f, 0x93 };
static char     ds_msg[20];
static uint8_t  ds_msg_have;
/*
 * Late entry: the header is also repeated in the slow data (type 0x5n,
 * n bytes). The header bytes are kept in a 41-byte window, checked by
 * their CRC on every new byte, so the start need not be found.
 */
static uint8_t  ds_shdr[41];
static unsigned ds_shdr_n;
static int      ds_call_hdr;    /* header known for this call */
/*
 * The slow data has no error correction: one wrong bit among the 41
 * bytes and the window above fails, so a weak call kept its caller
 * unknown. Radios and gateways send the header at the start of a
 * superframe (nine blocks): each of its bits is also voted over the
 * superframes heard. Votes are capped so a new header soon wins.
 */
#define DS_SHDR_BLOCKS   9
#define DS_SHDR_VOTE_MAX 6
static int8_t   ds_svote[41 * 8];
static uint16_t ds_svote_have;  /* blocks voted at least once */

/* Header of the slow data: forgotten at the end of the call. */
static void dstar_slow_reset(void)
{
    ds_shdr_n = 0;
    ds_call_hdr = 0;
    memset(ds_svote, 0, sizeof(ds_svote));
    ds_svote_have = 0;
}

static void dstar_take_header(rtxStatus_t *status, const dstar_header_t *h);

/*
 * Take the 41 bytes when their CRC checks out, as received or with the
 * bits a header does not use cleared, as MMDVMHost does: some stations
 * set them after the CRC was made.
 */
static int dstar_slow_try(rtxStatus_t *status, const uint8_t raw[41])
{
    dstar_header_t h;
    unsigned i;

    if (dstar_header_unpack(raw, &h) != 0) {
        uint8_t clean[41];

        memcpy(clean, raw, sizeof(clean));
        clean[0] &= 0x68u;      /* repeater, interrupted, urgent */
        clean[1] = 0;
        clean[2] = 0;
        for (i = 3; i < 39; i++)
            clean[i] &= 0x7fu;
        if (dstar_header_unpack(clean, &h) != 0)
            return 0;
        /* A second CRC try: the text must look like callsigns too. */
        for (i = 3; i < 39; i++)
            if (clean[i] < ' ' || clean[i] == 0x7f)
                return 0;
    }
    if (h.my[0] <= ' ' || h.my[0] >= 0x7f)
        return 0;
#if defined(PLATFORM_C62)
    printf("dv rx: D-STAR header from the slow data\n");
#endif
    dstar_take_header(status, &h);
    return 1;
}

/* Block blk (0..9) of a superframe, b its 6 bytes: vote, then try. */
static void dstar_slow_vote(rtxStatus_t *status, unsigned blk,
                            const uint8_t *b)
{
    uint8_t raw[41];
    uint8_t type = (uint8_t) (b[0] ^ (blk < 8 ? 0x55u : 0x51u));
    unsigned at = blk * 40u;
    unsigned len = blk < 8 ? 40 : 8;
    unsigned i;

    if (ds_call_hdr || blk >= DS_SHDR_BLOCKS)
        return;
    /* The type byte may have one wrong bit as well. */
    if ((type & (uint8_t) (type - 1u)) != 0)
        return;
    for (i = 0; i < len; i++) {
        int8_t *v = &ds_svote[at + i];

        if ((b[1 + (i >> 3)] >> (i & 7)) & 1u) {
            if (*v < DS_SHDR_VOTE_MAX)
                (*v)++;
        } else if (*v > -DS_SHDR_VOTE_MAX) {
            (*v)--;
        }
    }
    ds_svote_have |= (uint16_t) (1u << blk);
    if (ds_svote_have != (1u << DS_SHDR_BLOCKS) - 1u)
        return;
    memset(raw, 0, sizeof(raw));
    for (i = 0; i < sizeof(ds_svote); i++)
        if (ds_svote[i] > 0)
            raw[i >> 3] = (uint8_t) (raw[i >> 3] | (1u << (i & 7)));
    dstar_slow_try(status, raw);
}

static void dstar_slow_header(rtxStatus_t *status, const uint8_t *b,
                              unsigned len)
{
    unsigned i;

    for (i = 0; i < len && !ds_call_hdr; i++) {
        if (ds_shdr_n == sizeof(ds_shdr)) {
            memmove(ds_shdr, ds_shdr + 1, sizeof(ds_shdr) - 1);
            ds_shdr_n--;
        }
        ds_shdr[ds_shdr_n++] = b[i];
        if (ds_shdr_n == sizeof(ds_shdr))
            dstar_slow_try(status, ds_shdr);
    }
}

/*
 * One 6-byte slow data block (two frames). Type 0x40..0x43: text
 * message, block n carries characters 5n..5n+4. The four blocks give
 * the 20-character message, shown when no callsign is (late entry).
 * blk: which block of the superframe, 0 to 9.
 */
static void dstar_slow_block(rtxStatus_t *status, unsigned blk)
{
    uint8_t b[6];
    unsigned n;

    memcpy(b, slow[0], 3);
    memcpy(b + 3, slow[1], 3);
    dstar_slow_vote(status, blk, b);
    if ((b[0] & 0xf0u) == 0x50u) {
        n = b[0] & 0x0fu;
        dstar_slow_header(status, b + 1, n > 5 ? 5 : n);
        return;
    }
    if ((b[0] & 0xf0u) != 0x40u)
        return;
    n = b[0] & 0x0fu;
    if (n > 3)
        return;
    memcpy(ds_msg + 5 * n, b + 1, 5);
    ds_msg_have |= (uint8_t) (1u << n);
    if (ds_msg_have == 0x0f) {
        char show[21];
        unsigned i;

        for (i = 0; i < 20; i++)
            show[i] = (ds_msg[i] >= 0x20 && ds_msg[i] < 0x7f) ? ds_msg[i] : ' ';
        show[20] = '\0';
        for (i = 20; i > 0 && show[i - 1] == ' '; i--)
            show[i - 1] = '\0';
        memcpy(status->dstar_msg, show, sizeof(status->dstar_msg));
        /* The message stands in for the callsign until a header. */
        if (!ds_call_hdr && show[0] != '\0')
            remember(status, show);
        ds_msg_have = 0;
    }
}

static void dstar_emit_one(void)
{
    if (ds_pend_n <= 0 || pcm_n >= 4)
        return;
    take_voice(MBE_DSTAR, ds_pend[ds_pend_r]);
    ds_pend_r = (ds_pend_r + 1) % DS_RX_RING;
    ds_pend_n--;
}

static void dstar8_frame(rtxStatus_t *status)
{
    uint8_t voice[9];
    uint8_t slowb[3];
    size_t base;
    unsigned i;

    /*
     * Every 21st frame carries the data sync: realign on it within
     * +-DS_LAG bits. Three superframes without it end the call (no end
     * pattern received, carrier lost, or another station's noise).
     */
    /*
     * End of transmission (55 55 55 55 c8 7a, LSB first) where the
     * next frame would start. Without this the frames after it, then
     * the noise once the carrier drops, were played as voice until
     * three syncs were missed: the odd sounds at each call end.
     */
    {
        static const uint8_t eot[6] = { 0x55, 0x55, 0x55, 0x55,
                                        0xc8, 0x7a };
        unsigned o;
        int found = 0;

        /*
         * At the frame start (up to 4 errors), or anywhere inside the
         * frame (up to 2): a call can end off the frame grid, and
         * that frame, half pattern, played as a burst of noise.
         */
        for (o = 0; o < 96 && !found; o++) {
            int lim = o == 0 ? 4 : 2;
            int e = 0;

            if ((size_t) (DS_LAG + ds_off) + o + 48 > ds_bn)
                break;
            for (i = 0; i < 48 && e <= lim; i++)
                if (ds_bit((size_t) (DS_LAG + ds_off) + o + i) !=
                    (int) ((eot[i >> 3] >> (i & 7)) & 1u))
                    e++;
            found = e <= lim;
        }
        if (found) {
#if defined(PLATFORM_C62)
            printf("dv rx: D-STAR end of call after %u frames\n", ds_fr);
#endif
            ds_in_voice = 0;
            dstar_slow_reset();
            locked = 0;
            ds_drop((size_t) (DS_LAG + ds_off) + 48);
            ds_off = 0;
            return;
        }
    }
    /*
     * A sync where none was expected: frames went missing (a lost
     * receive half is exactly one frame), so the count is off. Take
     * it as the superframe start; one bit error at most, so voice
     * data does not pass for it.
     */
    if ((ds_fr % 21u) != 0) {
        int d;

        for (d = -DS_LAG; d <= DS_LAG; d++) {
            if (ds_dsync_err((size_t) (DS_LAG + ds_off + d + 72)) <= 1) {
#if defined(PLATFORM_C62)
                printf("dv rx: D-STAR sync at frame %u, expected at 21\n",
                       ds_fr % 21u);
#endif
                ds_fr = 0;
                break;
            }
        }
    }
    if ((ds_fr % 21u) == 0) {
        int best = 25;
        int best_d = 0;
        int d;

        for (d = -DS_LAG; d <= DS_LAG; d++) {
            int e = ds_dsync_err((size_t) (DS_LAG + ds_off + d + 72));

            if (e < best) {
                best = e;
                best_d = d;
            }
        }
        if (best <= 4) {
            ds_off += best_d;
            ds_missed = 0;
        } else {
#if defined(PLATFORM_C62)
            printf("dv rx: D-STAR sync missed (frame %u, best %d errors"
                   " at %+d bits)\n", ds_fr, best, best_d);
#endif
            if (++ds_missed >= 3) {
#if defined(PLATFORM_C62)
                printf("dv rx: D-STAR call ended after %u frames\n", ds_fr);
#endif
                ds_in_voice = 0;
                locked = 0;
                return;
            }
        }
    }
    base = (size_t) (DS_LAG + ds_off);

    memset(voice, 0, sizeof(voice));
    memset(slowb, 0, sizeof(slowb));
    for (i = 0; i < 72; i++) {
        if (ds_bit(base + i))
            voice[i >> 3] = (uint8_t) (voice[i >> 3] |
                (uint8_t) (0x80u >> (i & 7)));
    }
    /* Slow data bytes are sent LSB first. */
    for (i = 0; i < 24; i++) {
        if (ds_bit(base + 72 + i))
            slowb[i >> 3] = (uint8_t) (slowb[i >> 3] |
                (uint8_t) (1u << (i & 7)));
    }
    if (ds_pend_n >= DS_RX_RING) {
        ds_pend_r = (ds_pend_r + 1) % DS_RX_RING;
        ds_pend_n--;
        st_rx_drop++;
    }
    memcpy(ds_pend[(ds_pend_r + ds_pend_n) % DS_RX_RING], voice, 9);
    ds_pend_n++;
    if ((ds_fr % 21u) == 0)
        st_rx_sf++;
    /*
     * Keep the call on screen while frames come in: the screen drops
     * 300 ms after the last refresh, less than one superframe.
     */
    meta_tick = getTick();
    if ((ds_fr % 21u) != 0) {
        /* Text message: blocks of two frames after the sync frame. */
        unsigned k = (ds_fr % 21u) - 1u;

        for (i = 0; i < 3; i++)
            slow[slow_n % 2u][i] = (uint8_t) (slowb[i] ^ dstar_slow_scr[i]);
        slow_n++;
        if ((k & 1u) == 1u)
            dstar_slow_block(status, k / 2u);
    } else {
        slow_n = 0;
    }
    ds_fr++;
    ds_drop((size_t) (96 + ds_off));
    ds_off = 0;
}

static int ds_score(size_t pos, const uint8_t *sync, int inv)
{
    int hit = 0;
    size_t i;

    for (i = 0; i < DSTAR_SYNC_BITS; i++) {
        int b = ds_bits[pos + i] ? 1 : 0;

        if (inv)
            b ^= 1;
        if (b == (sync[i] ? 1 : 0))
            hit++;
    }
    return hit;
}

/*
 * Late entry: no header (missed, or the call started before the
 * squelch opened). The data sync alone, exact, in either polarity,
 * starts voice; no callsign until the slow data text comes.
 */
static int dstar8_late_entry(rtxStatus_t *status)
{
    size_t p;
    int pol;

    if (ds_bn < 72 + 24 + DS_LAG)
        return 0;
    for (p = 72 + DS_LAG; p + 24 <= ds_bn; p++) {
        for (pol = 0; pol < 2; pol++) {
            ds_pol = pol;
            if (ds_dsync_err(p) == 0) {
#if defined(PLATFORM_C62)
                printf("dv rx: D-STAR late entry, polarity %s\n",
                       pol ? "inverted" : "normal");
#endif
                ds_drop(p - 72 - DS_LAG);
                /*
                 * A fade ends the voice after three missed syncs and
                 * comes back here in the same call: the slow data
                 * header collected so far is kept (it spans nine
                 * blocks). It is cleared at the end of the call.
                 * Until a message or a header, the call is shown as
                 * D-STAR, so the caller card comes up with the voice.
                 */
                if (!ds_call_hdr && status->dv_rx[0] == '\0')
                    remember(status, "D-STAR");
                ds_in_voice = 1;
                ds_fr = 0;
                ds_off = 0;
                ds_missed = 0;
                slow_n = 0;
                locked = 1;
                return 1;
            }
        }
    }
    ds_pol = 0;
    return 0;
}

/* One header field as a string: printable only, no trailing spaces. */
static void dstar_field(char *dst, const char *src, unsigned len)
{
    unsigned i;

    for (i = 0; i < len; i++)
        dst[i] = (src[i] > ' ' && src[i] < 0x7f) ? src[i] : ' ';
    while (len > 0 && dst[len - 1] == ' ')
        len--;
    dst[len] = '\0';
}

/* A header, from the air or from the slow data: on screen, for Auto. */
static void dstar_take_header(rtxStatus_t *status, const dstar_header_t *h)
{
    char text[21];

    dstar_field(status->dstar_my, h->my, 8);
    dstar_field(status->dstar_sfx, h->sfx, 4);
    dstar_field(status->dstar_ur, h->ur, 8);
    dstar_field(status->dstar_rpt1, h->rpt1, 8);
    dstar_field(status->dstar_rpt2, h->rpt2, 8);

    memcpy(ds_rpt1_rx, h->rpt1, 8);
    memcpy(ds_rpt2_rx, h->rpt2, 8);
    ds_hdr_rx = 1;
    ds_call_hdr = 1;
    call_text(text, sizeof(text), h->my, h->ur);
    remember(status, text);
}

static void dstar8_rx(rtxStatus_t *status)
{
    uint8_t sync[DSTAR_SYNC_BITS];
    size_t need = DSTAR_SYNC_BITS + DSTAR_HDR_BITS;
    size_t p;
    size_t best_p = 0;
    int best = 0;
    int best_inv = 0;

    if (ds_in_voice) {
        while (ds_in_voice && ds_bn >= 96 + 2 * DS_LAG)
            dstar8_frame(status);
        return;
    }
    if (ds_bn < DSTAR_SYNC_BITS)
        return;
    dstar_sync_bits(sync);
    for (p = 0; p + DSTAR_SYNC_BITS <= ds_bn; p++) {
        int hit = ds_score(p, sync, 0);
        int inv = ds_score(p, sync, 1);

        if (hit > best) {
            best = hit;
            best_p = p;
            best_inv = 0;
        }
        if (inv > best) {
            best = inv;
            best_p = p;
            best_inv = 1;
        }
    }
    if (best >= 40 && best_p + need <= ds_bn) {
        uint8_t hdrbits[DSTAR_HDR_BITS];
        dstar_header_t hdr;
        size_t i;

        for (i = 0; i < DSTAR_HDR_BITS; i++) {
            int b = ds_bits[best_p + DSTAR_SYNC_BITS + i] ? 1 : 0;

            if (best_inv)
                b ^= 1;
            hdrbits[i] = (uint8_t) b;
        }
        if (dstar_header_decode(hdrbits, &hdr) != 0) {
            ds_drop(best_p + DSTAR_SYNC_BITS);
            return;
        }
        ds_pol = best_inv;
#if defined(PLATFORM_C62)
        /* Which way the other station's GMSK arrives (TX polarity check). */
        printf("dv rx: D-STAR header, polarity %s\n",
               best_inv ? "inverted" : "normal");
#endif
        /* Keep DS_LAG bits before the first voice frame. */
        ds_drop(best_p + need - DS_LAG);
        dstar_take_header(status, &hdr);
        ds_in_voice = 1;
        ds_fr = 0;
        ds_off = 0;
        ds_missed = 0;
        slow_n = 0;
        locked = 1;
        while (ds_in_voice && ds_bn >= 96 + 2 * DS_LAG)
            dstar8_frame(status);
        return;
    }
    if (best >= 40) {
        ds_drop(best_p);
        return;
    }
    if (dstar8_late_entry(status)) {
        while (ds_in_voice && ds_bn >= 96 + 2 * DS_LAG)
            dstar8_frame(status);
        return;
    }
    if (ds_bn > need + 64)
        ds_drop(ds_bn - (need + 64));
}

static void nxdn_store_bit(uint8_t *p, unsigned i, int bit)
{
    uint8_t mask = (uint8_t) (0x80u >> (i & 7));

    if (bit)
        p[i >> 3] = (uint8_t) (p[i >> 3] | mask);
    else
        p[i >> 3] = (uint8_t) (p[i >> 3] & (uint8_t) ~mask);
}

static void nxdn_took(int r, uint8_t kind, uint8_t lich, const uint8_t *l3,
                      size_t len)
{
#ifdef C62_NXDN_DIAG
    if (r & NXDN_L3_MSG)
        nx_diag_put(kind, lich, l3, len);
#else
    if ((r & NXDN_L3_MSG) && (l3[0] & 0x3f) != NXDN_MSG_VCALL)
        nx_diag_put(kind, lich, l3, len);
#endif
}

/*
 * Layer 3 of one frame: the SACCH superframe (four parts, structure
 * 3,2,1,0, in superframe frames only) and the FACCH1 of header,
 * TX_REL and stolen voice halves. They give the IDs (VCALL, TX_REL)
 * and the talker alias.
 */
static void nxdn_take_part(const nxdn_frame_t *frame,
                           const uint8_t packed[48],
                           rtxStatus_t *status, char *text, size_t cap)
{
    uint8_t l3[10];
    uint8_t lich = nx_lich(frame);
    int r;

    nxdn_ran_rx = frame->ran;
    if (frame->fct == 2 || frame->fct == 3) {
        r = nxdn_l3_sacch(&nx_l3, frame->structure, frame->payload);
        nxdn_took(r, DV_NXDN_DIAG_SACCH, lich, nx_l3.sf, sizeof(nx_l3.sf));
    }
#ifdef C62_NXDN_DIAG
    else {
        uint8_t part[4];

        /* SACCH outside a superframe (fct 0) or of a UDCH frame. */
        part[0] = frame->structure;
        memcpy(part + 1, frame->payload, 3);
        nx_diag_put(DV_NXDN_DIAG_SACCH_NS, lich, part, sizeof(part));
    }
    if (frame->fct == 1)
        nx_diag_put(DV_NXDN_DIAG_UDCH, lich, packed + 12, 14);
#endif
    if (frame->option != 3) {
        if (nxdn_facch1_decode(packed, l3) == 0) {
            r = nxdn_l3_message(&nx_l3, l3, sizeof(l3));
            nxdn_took(r, DV_NXDN_DIAG_FACCH1, lich, l3, sizeof(l3));
        }
#ifdef C62_NXDN_DIAG
        else {
            nx_diag_put(DV_NXDN_DIAG_FACCH1_BAD, lich, packed + 12, 14);
        }
#endif
    }
    if (nx_l3.ids) {
        nxdn_src_rx = nx_l3.src;
        nxdn_dst_rx = nx_l3.dst;
    }
    if (strncmp(status->nxdn_alias, nx_l3.alias,
                sizeof(status->nxdn_alias)) != 0)
        sniprintf(status->nxdn_alias, sizeof(status->nxdn_alias), "%s",
                  nx_l3.alias);
    if (nx_l3.ids)
        sniprintf(text, cap, "%u>%u r%u",
                  nx_l3.src, nx_l3.dst, frame->ran);
    else
        sniprintf(text, cap, "r%u", frame->ran);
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

    nxdn_sync_dibits(sync);
    if (nx_soft) {
        size_t p;

        if (nx_dn < 192)
            return 0;
        at = -1;
        for (p = 0; p + 192 <= nx_dn; p++) {
            unsigned k;
            int inv = 1;
            int same = 1;

            for (k = 0; k < 10; k++) {
                if (nx_db[p + k] != sync[k])
                    same = 0;
                if (nx_db[p + k] != (uint8_t) (sync[k] ^ 2))
                    inv = 0;
            }
            if (same || inv) {
                at = (int) p;
                rx_invert = inv;
                break;
            }
        }
        if (at < 0)
            return 0;
        memcpy(dibits, nx_db + at, 192);
        if (rx_invert) {
            for (i = 0; i < 192; i++)
                dibits[i] = (uint8_t) (dibits[i] ^ 2);
        }
        memmove(nx_db, nx_db + at + 192, nx_dn - (size_t) at - 192);
        nx_dn -= (size_t) at + 192;
    } else {
    if (sps == 0)
        return 0;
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
    }
    nxdn_pn_dibits(dibits);
    nxdn_dibits_to_bits(dibits, packed);
    if (nxdn_frame_decode(packed, &frame) != 0) {
        if (!nx_soft)
            drop_front((size_t) at + (size_t) sps);
        return 0;
    }

    /*
     * RAN 0 listens to every access number. A non-zero RAN drops
     * frames that belong to another repeater.
     */
    if (status->dv.nxdn_ran != 0 &&
        frame.ran != (status->dv.nxdn_ran & 0x3f)) {
        if (!nx_soft)
            drop_front((size_t) at + 192u * (size_t) sps);
        return 1;
    }

    nxdn_take_part(&frame, packed, status, text, sizeof(text));
    remember(status, text);
    /* Stop restarting the clock on every noisy symbol. */
    nx_rxm.onset_reacquire = false;
    nx_quiet = 0;
    /*
     * Option 3 is four voice slots. Anything else has stolen FACCH
     * where a vocoder frame would be.
     */
    if (frame.option == 3) {
        unsigned k;

        st_rx_sf++;
        for (k = 0; k < 4; k++) {
            if (nxdn_pend_n >= NX_RX_RING) {
                /* Too far behind: drop the oldest slot. */
                nxdn_pend_r = (nxdn_pend_r + 1) % NX_RX_RING;
                nxdn_pend_n--;
                st_rx_drop++;
            }
            memcpy(nxdn_pend[(nxdn_pend_r + nxdn_pend_n) % NX_RX_RING],
                   frame.voice + 9 * k, 9);
            nxdn_pend_n++;
        }
    }
    if (!nx_soft)
        drop_front((size_t) at + 192u * (size_t) sps);
    locked = 1;
    return 1;
}

#ifdef CONFIG_YSF
static void ysf_queue(uint8_t kindb, const uint8_t *src, size_t n)
{
    int w;

    if (ysf_slot_n >= 8) {
        ysf_slot_r = (ysf_slot_r + 1) & 7;
        ysf_slot_n--;
    }
    w = (ysf_slot_r + ysf_slot_n) & 7;
    memset(ysf_slot[w], 0, sizeof(ysf_slot[w]));
    if (n > sizeof(ysf_slot[w]))
        n = sizeof(ysf_slot[w]);
    memcpy(ysf_slot[w], src, n);
    ysf_slot_kind[w] = kindb;
    ysf_slot_n++;
}

static void ysf_emit_one(void)
{
    uint8_t *s;
    int idx;

    if (ysf_slot_n <= 0 || pcm_n >= 4 || !mbe_available())
        return;
    idx = ysf_slot_r;
    s = ysf_slot[idx];
    if (ysf_slot_kind[idx] == 2) {
        int16_t *dst = pcm_q[(pcm_r + pcm_n) & 3];

        if (mbe_decode_ambe49(s, dst) == 0) {
            pcm_n++;
        }
    } else if (ysf_slot_kind[idx] == 3) {
        int16_t *dst = pcm_q[(pcm_r + pcm_n) & 3];

        if (mbe_decode_imbe_vw(s, dst) == 0)
            pcm_n++;
    } else {
        take_voice(MBE_PLUS, s);
    }
    ysf_slot_r = (ysf_slot_r + 1) & 7;
    ysf_slot_n--;
}

static int ysf_keep_who(const uint8_t *src)
{
    unsigned i;
    unsigned n = 0;

    if (src == NULL)
        return 0;
    for (i = 0; i < 10; i++) {
        unsigned c = src[i];

        if (c == 0)
            break;
        if (c != ' ' && (c < 0x20u || c > 0x7eu))
            return 0;
        if (c != ' ')
            n++;
    }
    if (n == 0)
        return 0;
    n = 0;
    for (i = 0; i < 10 && src[i] != 0; i++)
        ysf_who[n++] = (char) src[i];
    while (n > 0 && ysf_who[n - 1] == ' ')
        n--;
    ysf_who[n] = '\0';
    return 1;
}

#if defined(CONFIG_DVAUTO) && defined(CONFIG_YSF)
/* Dibits that differ between two words of 8 dibits. */
static int auto_m17_dist(uint16_t a, uint16_t b)
{
    uint16_t x = (uint16_t) (a ^ b);
    int d = 0;

    while (x != 0) {
        if (x & 3u)
            d++;
        x >>= 2;
    }
    return d;
}

#ifdef AUTO_P25
/* The network ID out of a frame's symbols; < 0 if it does not decode. */
static int auto_p25_nid(const int8_t *sym, uint16_t *nac)
{
    uint8_t bits[64];
    uint8_t duid;
    unsigned i;

    for (i = 0; i < 32; i++)
        p25_symBits(sym[p25_dataPos(24 + i)], &bits[2 * i],
                    &bits[2 * i + 1]);
    return p25_decodeNid(bits, nac, &duid);
}

static void auto_p25_sync(void *user, const struct p25SyncInfo *info)
{
    (void) user;
    (void) info;
    auto_p25_syncs++;
}

/* A symbol after a sync. Only the NID is read: the next sync is then
 * looked for at once. */
static enum p25SymAnswer auto_p25_symbol(void *user, unsigned k,
                                         int8_t value)
{
    uint16_t nac;

    (void) user;
    if (k <= P25_NID_END)
        auto_p25_sym[k] = value;
    if (k < P25_NID_END)
        return P25_SYM_MORE;
    if (auto_p25_nid(auto_p25_sym, &nac) < 0 &&
        auto_p25_nid(auto_p25_rxm.alt, &nac) < 0)
        return P25_SYM_LOST;
    auto_p25_nids++;
    if (auto_p25_run > 0 && nac == auto_p25_nac &&
        auto_p25_n - auto_p25_at <= P25_AUTO_WINDOW)
        auto_p25_run++;
    else
        auto_p25_run = 1;
    auto_p25_nac = nac;
    auto_p25_at = auto_p25_n;
    auto_p25_hint = 1;
    if (auto_p25_run >= P25_AUTO_RUN && !auto_p25) {
        auto_p25 = 1;
#if defined(PLATFORM_C62)
        printf("dv auto: P25 NAC %03x%s, level %d, DC %d\n",
               (unsigned) nac, auto_p25_rxm.inverted ? ", inverted" : "",
               (int) auto_p25_rxm.level, (int) auto_p25_rxm.dc);
#endif
    }
    return P25_SYM_LOST;
}
#endif

void dv_link_auto_p25(const int16_t *samples, size_t n)
{
#ifdef AUTO_P25
    /* A mode followed keeps the receiver until its call ends */
    if (!auto_on || auto_lock >= 0 || samples == NULL)
        return;
    auto_p25_n += (uint32_t) n;
    p25Demod_process(&auto_p25_rxm, samples, (unsigned) n);
#else
    (void) samples;
    (void) n;
#endif
}

/* One received dibit (polarity as received) into the M17 sync search. */
static void auto_m17_dibit(uint8_t dibit)
{
    static const uint16_t words[2] = { 0xFF5Du, 0x55F7u };
    uint32_t gap;
    int w;

    auto_m17_sr = (uint16_t) ((auto_m17_sr << 2) | (dibit & 3u));
    auto_m17_n++;
    if (auto_m17_n < 8)
        return;
    for (w = 0; w < 2; w++)
        if (auto_m17_dist(auto_m17_sr, words[w]) <= 1)
            break;
    if (w == 2)
        return;
    gap = auto_m17_n - auto_m17_at;
    if (auto_m17_run > 0 && words[w] == auto_m17_word &&
        gap >= M17_FRAME_SYMBOLS - 1 && gap <= M17_FRAME_SYMBOLS + 1) {
        auto_m17_run++;
    } else if (auto_m17_run > 0 && gap < M17_FRAME_SYMBOLS - 1) {
        /* Inside a frame: a false match, or the same sync again. */
        return;
    } else {
        auto_m17_run = 1;
        auto_m17_word = words[w];
    }
    auto_m17_at = auto_m17_n;
    if (auto_m17_run >= M17_SYNC_RUN && !auto_m17) {
        auto_m17 = 1;
        auto_hint = 1;
#if defined(PLATFORM_C62)
        printf("dv auto: M17 stream sync %04x x%d\n",
               (unsigned) auto_m17_word, auto_m17_run);
#endif
    }
}
#endif

/*
 * Receive polarity. A transmitter (or a receive path) with the other
 * FM sense sends the same frames with every symbol negated: dibit
 * XOR 2. When no sync is found, look for an inverted sync whose
 * frame decodes; then flip the buffer and every dibit that follows.
 * Only a frame that passes its FICH CRC switches the polarity.
 */
static int ysf_try_inverted(void)
{
    static uint8_t inv[sizeof(ysf_db)];
    uint8_t packed[YSF_FRAME_BYTES];
    ysf_fich fich;
    size_t at;
    size_t i;

    for (i = 0; i < ysf_dn; i++)
        inv[i] = (uint8_t) (ysf_db[i] ^ 2u);
    at = ysf_find_sync(inv, ysf_dn, YSF_SYNC_MAX_ERRORS);
    if (at == (size_t) -1 || at + YSF_FRAME_DIBITS > ysf_dn)
        return 0;
    ysf_dibits_to_bytes(inv + at, YSF_FRAME_DIBITS, packed);
    if (!ysf_fich_decode(packed + YSF_SYNC_BYTES, &fich))
        return 0;
    memcpy(ysf_db, inv, ysf_dn);
    ysf_inv ^= 2u;
    return 1;
}

static int pull_ysf(rtxStatus_t *status)
{
    size_t at;
    uint8_t packed[YSF_FRAME_BYTES];
    ysf_fich fich;
    uint8_t dch[20];
    int dch_ok;
    char text[21];
    const uint8_t *payload;
    unsigned b;

    if (ysf_dn < YSF_FRAME_DIBITS)
        return 0;
    at = ysf_find_sync(ysf_db, ysf_dn, YSF_SYNC_MAX_ERRORS);
    if (at == (size_t) -1 && ysf_try_inverted())
        at = ysf_find_sync(ysf_db, ysf_dn, YSF_SYNC_MAX_ERRORS);
    if (at == (size_t) -1) {
        if (ysf_dn > 40) {
            memmove(ysf_db, ysf_db + ysf_dn - 40, 40);
            ysf_dn = 40;
        }
        return 0;
    }
    if (at + YSF_FRAME_DIBITS > ysf_dn) {
        if (at > 0) {
            memmove(ysf_db, ysf_db + at, ysf_dn - at);
            ysf_dn -= at;
        }
        return 0;
    }
    auto_hint = 1;
    ysf_dibits_to_bytes(ysf_db + at, YSF_FRAME_DIBITS, packed);
    memset(dch, 0, sizeof(dch));
    dch_ok = 1;
    if (!ysf_frame_decode(packed, &fich, dch, NULL, NULL)) {
        /*
         * The voice does not depend on the DCH: a frame whose FICH
         * checks out is kept even when a fade broke the DCH CRC,
         * instead of dropping five voice blocks for a callsign.
         */
        if (!ysf_fich_decode(packed + YSF_SYNC_BYTES, &fich) ||
            fich.fi != YSF_FI_COMMUNICATION) {
            ysf_d_fich++;
#if defined(PLATFORM_C62)
            if (ysf_d_fich <= 5)
                printf("dv rx: C4FM FICH failed after %u frames (sync"
                       " errors %u)\n", ysf_d_ok, ysf_sync_errors(packed));
#endif
            memmove(ysf_db, ysf_db + at + 1, ysf_dn - at - 1);
            ysf_dn -= at + 1;
            return 0;
        }
        memset(dch, 0, sizeof(dch));
        dch_ok = 0;
    }
    memmove(ysf_db, ysf_db + at + YSF_FRAME_DIBITS,
            ysf_dn - at - YSF_FRAME_DIBITS);
    ysf_dn -= at + YSF_FRAME_DIBITS;

    if (status->dv.ysf_rx_dgid != 0 &&
        fich.fi == YSF_FI_COMMUNICATION &&
        fich.sc != (status->dv.ysf_rx_dgid & 0x7f)) {
        ysf_d_dgid++;
        ysf_d_sc = fich.sc;
        locked = 1;
        ysf_rej = 1;
        meta_tick = getTick();
        return 1;
    }

    memset(text, 0, sizeof(text));
    /*
     * DN frames rewrite the ten bytes in front of the DG-ID on
     * every block, so the callsign flickered. Keep the source from
     * the header and only refresh the DG-ID afterwards.
     */
    ysf_rej = 0;
    if (fich.fi == YSF_FI_HEADER)
        ysf_keep_who(dch + 10);
    /*
     * Header lost (weak repeater, late entry): the source also rides
     * in the communication frames, CSD1 of FN 0 in V/D mode 1 and Data
     * FR (destination then source), the DCH of FN 1 in DN.
     */
    if (ysf_who[0] == '\0' && dch_ok &&
        fich.fi == YSF_FI_COMMUNICATION) {
        if (fich.dt == YSF_DT_VD_MODE2 && fich.fn == 1)
            ysf_keep_who(dch);
        else if ((fich.dt == YSF_DT_VD_MODE1 ||
                  fich.dt == YSF_DT_DATA_FR) && fich.fn == 0)
            ysf_keep_who(dch + 10);
    }
    if (ysf_who[0] != '\0')
        sniprintf(text, sizeof(text), "%s dg%u", ysf_who, fich.sc);
    else
        sniprintf(text, sizeof(text), "dg%u", fich.sc);
    if (text[0] != '\0')
        remember(status, text);

    ysf_d_ok++;
    ysf_d_dt = fich.dt;
    ysf_d_fn = fich.fn;
    ysf_d_ft = fich.ft;
    ysf_d_sc = fich.sc;
    if (fich.fi == YSF_FI_COMMUNICATION) {
        /* Console stats: one C4FM frame counts as a superframe. */
        st_rx_sf++;
        ysf_d_voice++;
        if (ysf_slot_n >= 4)
            st_rx_drop += (unsigned) ysf_slot_n - 3u;
        payload = packed + YSF_SYNC_BYTES + YSF_FICH_BYTES;
        if (fich.dt == YSF_DT_VD_MODE1) {
            for (b = 0; b < YSF_BLOCKS; b++)
                ysf_queue(1, payload + 18 * b + 9, 9);
        } else if (fich.dt == YSF_DT_VD_MODE2) {
            for (b = 0; b < YSF_BLOCKS; b++) {
                uint8_t parms[7];

                ysf_vd2_unpack(payload + 18 * b + 5, parms);
                ysf_queue(2, parms, 7);
            }
        } else if (fich.dt == YSF_DT_VOICE_FR) {
            /*
             * VW (voice full rate, IMBE 144 bits a block). The first
             * frame after the header (FN 0, FT 1) carries a DCH in
             * its first 45 bytes and two voice blocks; every other
             * frame five (MMDVMHost YSFControl).
             */
            b = (fich.fn == 0 && fich.ft == 1) ? 3 : 0;
            for (; b < YSF_BLOCKS; b++)
                ysf_queue(3, payload + 18 * b, 18);
        }
    }
    locked = 1;
    ysf_rxm.onset_reacquire = false;
    ysf_quiet = 0;
    return 1;
}
#endif

#ifdef CONFIG_DMR
/*
 * DMR: 4FSK at 4800 symbols/s, root-raised cosine 0.2, outer symbols
 * at 1944 Hz. Same rate and dibit map as C4FM, so the C4FM modem
 * carries it with a smaller gain and DMR's own pulse. One slot is followed: its
 * bursts come every 288 symbols (60 ms). The other slot is another
 * call, the hotspot's filler, or no carrier at all (a radio in direct
 * mode keys 30 ms out of 60), so the demodulator only adapts on the
 * followed slot once it is found.
 */
static ysf_demod dmr_rxm;
static ysf_mod dmr_txm;
/*
 * The C62 sends C4FM at deviation word 0x1633 (23000 counts taken for
 * 2700 Hz); radio_C62 uses the same word in DMR. 23000 * 1944 / 2700
 * counts measured 3067 Hz on air (SDR, 30/12/2026), a hotspot stuck at
 * 4.8 % BER: the outer symbol is scaled by 1944 / 3067 to give 1944 Hz.
 */
#define DMR_TX_GAIN ((23000 * 256 / 2700) * 1944 / 2700 * 1944 / 3067)
/* Dibits kept in front of the burst, to find a sync one symbol early. */
#define DMR_LEAD 2
static uint8_t  dmr_db[720];
static size_t   dmr_dn;
static uint8_t  dmr_inv;      /* 2 when the received symbols are negated */
static int      dmr_track;    /* following a slot: its burst at dmr_db[DMR_LEAD] */
static int      dmr_seen;     /* that burst was handled */
static int      dmr_sf;       /* voice burst A..F as 0..5, -1 outside voice */
static unsigned dmr_miss;     /* bursts in a row without the sync expected */
static uint32_t dmr_sym;      /* dibits taken from the demodulator */
static dmr_emb_lc dmr_elc;
static dmr_lc   dmr_rx_lc;
static int      dmr_have_lc;
/*
 * Voice syncs found where the superframe put them (after burst F),
 * since the lock: Auto takes DMR on two of them (three syncs 360 ms
 * apart) when the link control does not decode, as on a weak signal.
 */
static int      dmr_vsync_run;
/*
 * Auto mode: the slot followed carried a burst that is no call (idle,
 * CSBK, data): the next burst followed is the other slot's.
 */
static int      dmr_hop;
/* Auto: where a data sync without a slot type was last seen, 0 none */
static uint32_t dmr_inv_cand[2];
/* Auto: data bursts in a row with a sound slot type, and their CC */
static int      dmr_idle_run;
static uint8_t  dmr_idle_cc;
#define DMR_IDLE_RUN 8
static unsigned dmr_d_found;  /* syncs found while searching (console) */
static uint8_t  dmr_pend[12][9];
static int      dmr_pend_n;
static int      dmr_pend_r;
static unsigned dmr_d_burst, dmr_d_voice, dmr_d_hdr, dmr_d_term;
static unsigned dmr_d_lcbad, dmr_d_emb, dmr_d_resync;
static uint8_t  dmr_d_cc;
static int      dmr_d_sync;
/* Transmit */
/*
 * Voice frames wait in a queue filled from the first header, as in C4FM:
 * with a single burst of three, coded once the previous one had left, a
 * screen redraw was enough to send 60 ms of silence instead.
 */
#define DMR_MIC_RING 10
#define DMR_TXQ      12
static int16_t  dmr_mic[DMR_MIC_RING][MBE_PCM];
static int      dmr_mic_n;
static uint8_t  dmr_txq[DMR_TXQ][9];
static int      dmr_txq_r;
static int      dmr_txq_n;
static int      dmr_hdr_left;
static int      dmr_term_left;
static int      dmr_closing;
static int      dmr_done;
static int      dmr_tx_n;     /* voice burst A..F of the next frame */
static unsigned dmr_tx_sf;    /* voice superframes sent */
static int      dmr_wake_left; /* BS_Dwn_Act CSBKs still to send */
static int      dmr_rpt;      /* through a repeater: TX and RX differ */
static int      dmr_lead_left; /* filler dibits before the first burst */
static int      dmr_wake_call; /* this call wakes the repeater, no more */
/* The next call's plan, from dv_link_dmr_plan() */
static int       dmr_plan_wake = 1;
static int       dmr_plan_wake_only;
static int       dmr_plan_aligned;
static long long dmr_plan_sync_ms;
static int       dmr_plan_gate;
static int      dmr_txgate;    /* the amplifier keyed on the bursts */
static uint32_t dmr_burst0;    /* stream sample of the first burst */
static int       dmr_plan_offset_ms;
/* What goes out on TS2 during a call on TS1, see dmr_tx() */
static uint8_t  dmr_tx_idle[DMR_BURST_DIBITS];
static uint8_t  dmr_frag[4][32];
static int dmr_prime_one(void);

static void dmr_queue(const uint8_t ambe[3][9])
{
    unsigned f;

    for (f = 0; f < 3; f++) {
        if (dmr_pend_n >= 12) {
            dmr_pend_r = (dmr_pend_r + 1) % 12;
            dmr_pend_n--;
            st_rx_drop++;
        }
        memcpy(dmr_pend[(dmr_pend_r + dmr_pend_n) % 12], ambe[f], 9);
        dmr_pend_n++;
    }
}

static void dmr_emit_one(void)
{
    if (dmr_pend_n <= 0 || pcm_n >= 4)
        return;
    take_voice(MBE_PLUS, dmr_pend[dmr_pend_r]);
    dmr_pend_r = (dmr_pend_r + 1) % 12;
    dmr_pend_n--;
}

static uint8_t dmr_cc_of(const rtxStatus_t *status);
static int      dmr_rej;      /* the call is on another colour code */
static int      dmr_heard_ts = -1; /* slot heard in Auto mode, -1 unknown */

/* Colour code filter, off with Moni CC and in Auto mode. */
static int dmr_cc_ok(const rtxStatus_t *status, uint8_t cc)
{
    if (auto_on || (status->dmr_moni & 1u))
        return 1;
    return cc == dmr_cc_of(status);
}

/*
 * Whether the call is heard: Moni TG takes every call; otherwise a
 * group call must be for a talkgroup of the channel or of its RX list,
 * and a private call for the radio ID. Voice waits for the LC.
 */
static int dmr_accept(const rtxStatus_t *status)
{
    uint8_t i;

    if (auto_on)
        return 1;
    if (dmr_rej)
        return 0;
    if (status->dmr_moni & 2u)
        return 1;
    if (!dmr_have_lc)
        return 0;
    if (dmr_rx_lc.flco == DMR_FLCO_PRIVATE)
        return dmr_rx_lc.dst == (status->dv.dpmr_own & 0xFFFFFFu);
    for (i = 0; i < status->dmr_ntg && i < DMR_CONTACT_MAX; i++)
        if (status->dmr_tg[i] == dmr_rx_lc.dst)
            return 1;
    return 0;
}

static void dmr_show(rtxStatus_t *status)
{
    char text[32];
    char src[12];
    char dst[13];
    const char *name;
    int priv;

    if (!dmr_accept(status))
        return;
    if (!dmr_have_lc) {
        remember(status, "DMR");
        return;
    }
    priv = dmr_rx_lc.flco == DMR_FLCO_PRIVATE;
    name = dmr_contact_name(status->dmr_contacts, dmr_rx_lc.src, true);
    if (name != NULL)
        sniprintf(src, sizeof(src), "%.11s", name);
    else
        sniprintf(src, sizeof(src), "%lu", (unsigned long) dmr_rx_lc.src);
    name = dmr_contact_name(status->dmr_contacts, dmr_rx_lc.dst,
                            priv != 0);
    if (name != NULL)
        sniprintf(dst, sizeof(dst), "%.11s", name);
    else
        sniprintf(dst, sizeof(dst), priv ? "%lu" : "TG%lu",
                  (unsigned long) dmr_rx_lc.dst);
    sniprintf(text, sizeof(text), "%s > %s", src, dst);
    remember(status, text);
}

/*
 * Timeslot asked on the channel: bit 5 of the flags byte selects TS1,
 * so a channel that never set it (and the default) follows TS2, the
 * slot an MMDVM simplex hotspot uses.
 */
static int dmr_ts_wanted(const rtxStatus_t *status)
{
    uint8_t f = status->dv.nxdn_96;

    return ((f & 0x80u) && (f & 0x20u)) ? 0 : 1;
}

/*
 * Whether a burst found at dmr_db[burst] is on the asked timeslot.
 * Only a repeater (base station syncs, with a CACH) or the direct-mode
 * TS1 / TS2 syncs say which slot a burst is on; mobile syncs of a radio
 * in plain direct mode, or of a hotspot, have no slot and are taken.
 */
static int dmr_on_slot(const rtxStatus_t *status, size_t burst, int sync)
{
    int want = dmr_ts_wanted(status);

    /*
     * Auto mode listens to whichever slot comes first, and notes it
     * so that an answer goes out on the same one.
     */
    if (auto_on) {
        if (sync == DMR_SYNC_TS1_VOICE || sync == DMR_SYNC_TS1_DATA)
            dmr_heard_ts = 0;
        else if (sync == DMR_SYNC_TS2_VOICE || sync == DMR_SYNC_TS2_DATA)
            dmr_heard_ts = 1;
        else if ((sync == DMR_SYNC_BS_VOICE || sync == DMR_SYNC_BS_DATA) &&
                 burst >= DMR_CACH_DIBITS) {
            int tc = dmr_cach_slot(dmr_db + burst - DMR_CACH_DIBITS);

            if (tc >= 0)
                dmr_heard_ts = tc;
        }
        return 1;
    }
    if (sync == DMR_SYNC_TS1_VOICE || sync == DMR_SYNC_TS1_DATA)
        return want == 0;
    if (sync == DMR_SYNC_TS2_VOICE || sync == DMR_SYNC_TS2_DATA)
        return want == 1;
    if ((sync == DMR_SYNC_BS_VOICE || sync == DMR_SYNC_BS_DATA) &&
        burst >= DMR_CACH_DIBITS) {
        int tc = dmr_cach_slot(dmr_db + burst - DMR_CACH_DIBITS);

        if (tc >= 0)
            return tc == want;
    }
    return 1;
}

static void dmr_take_lc(const dmr_lc *lc)
{
    /* Talker alias and GPS LCs ride the same field: only calls. */
    if (lc->flco != DMR_FLCO_GROUP && lc->flco != DMR_FLCO_PRIVATE)
        return;
    dmr_rx_lc = *lc;
    dmr_have_lc = 1;
}

static void dmr_call_end(const char *why)
{
#if defined(PLATFORM_C62)
    if (dmr_d_burst > 0)
        printf("dv rx: DMR %s: bursts %u, voice %u, headers %u,"
               " terminators %u, LC failed %u, EMB failed %u, resync %u,"
               " CC %u, sync %d, last %lu > %lu\n", why, dmr_d_burst,
               dmr_d_voice, dmr_d_hdr, dmr_d_term, dmr_d_lcbad,
               dmr_d_emb, dmr_d_resync, dmr_d_cc, dmr_d_sync,
               (unsigned long) dmr_rx_lc.src,
               (unsigned long) dmr_rx_lc.dst);
#else
    (void) why;
#endif
    dmr_d_burst = dmr_d_voice = dmr_d_hdr = dmr_d_term = 0;
    dmr_d_lcbad = dmr_d_emb = dmr_d_resync = 0;
}

static void dmr_lose(void)
{
    dmr_track = 0;
    dmr_seen = 0;
    dmr_sf = -1;
    dmr_miss = 0;
    dmr_have_lc = 0;
    dmr_vsync_run = 0;
    dmr_hop = 0;
    dmr_idle_run = 0;
    dmr_inv_cand[0] = dmr_inv_cand[1] = 0;
    dmr_rej = 0;
    dmr_elc.state = 0;
    dmr_rxm.gate_period = 0;
    dmr_rxm.gate_hold = false;
    /*
     * gate_drift is kept: it is the offset between the two clocks, not
     * the call's. Restarted from zero at each lock, it never settled
     * within a superframe, and from 0.1 % apart the sync of the next
     * one was missed.
     */
    dmr_rxm.onset_reacquire = true;
}

/*
 * One burst of the followed slot. Returns 1 when it belonged to a call.
 */
static int dmr_burst(rtxStatus_t *status, const uint8_t *d, int sync)
{
    uint8_t bits[DMR_BURST_BITS];
    uint8_t cc;
    uint8_t dt;

    dmr_dibits_to_bits(d, DMR_BURST_DIBITS, bits);
    if (sync != DMR_SYNC_NONE && !dmr_sync_is_voice(sync)) {
        uint8_t info[12];
        dmr_lc lc;

        int e;

        dmr_sf = -1;
        e = dmr_slot_type_get(bits, &cc, &dt);
        /*
         * Auto: data bursts in a row, each with a sound slot type and the
         * same colour code, are DMR even without a call (a repeater
         * sending only idle bursts and CSBKs).
         */
        if (e >= 0 && e <= 1 && (dmr_idle_run == 0 || cc == dmr_idle_cc))
            dmr_idle_run++;
        else
            dmr_idle_run = (e >= 0 && e <= 1);
        dmr_idle_cc = cc;
        if (e < 0)
            return 0;
        dmr_d_cc = cc;
        if (!dmr_cc_ok(status, cc)) {
            dmr_rej = 1;
            return 0;
        }
        dmr_rej = 0;
        if (dt != DMR_DT_LC_HEADER && dt != DMR_DT_TERMINATOR)
            return 0;
        dmr_d_burst++;
        (void) dmr_bptc_get(bits, info);
        if (dmr_full_lc_get(info, (dt == DMR_DT_LC_HEADER)
                                  ? DMR_MASK_LC_HEADER
                                  : DMR_MASK_TERMINATOR, &lc) == 0)
            dmr_take_lc(&lc);
        else
            dmr_d_lcbad++;
        dmr_show(status);
        if (dt == DMR_DT_TERMINATOR) {
            dmr_d_term++;
            dmr_call_end("end of call");
            dmr_have_lc = 0;
            dmr_rej = 0;
            return 2;
        }
        dmr_d_hdr++;
        dmr_elc.state = 0;
        return 1;
    }
    if (sync != DMR_SYNC_NONE) {
        if (dmr_sf == 5)
            dmr_vsync_run++;
        dmr_sf = 0;
    } else if (dmr_sf >= 0) {
        dmr_sf = (dmr_sf + 1) % 6;
    } else {
        return 0;
    }
    dmr_d_burst++;
    dmr_d_voice++;
    st_rx_sf++;
    if (dmr_sf > 0) {
        uint8_t pi;
        uint8_t lcss;
        dmr_lc lc;

        if (dmr_emb_get(bits, &cc, &pi, &lcss) >= 0) {
            dmr_d_cc = cc;
            dmr_rej = !dmr_cc_ok(status, cc);
            if (dmr_emb_lc_add(&dmr_elc, bits, lcss, &lc))
                dmr_take_lc(&lc);
        } else {
            dmr_d_emb++;
            dmr_elc.state = 0;
        }
    }
    if (dmr_accept(status)) {
        uint8_t ambe[3][9];

        dmr_voice_get(bits, ambe);
        dmr_queue(ambe);
    }
    dmr_show(status);
    return 1;
}

/*
 * Polarity. The data sync words are the voice ones with every symbol
 * negated, so a sync alone cannot tell the polarity: a voice sync read
 * upside down is a data sync. A data sync is only believed with a slot
 * type that decodes, and the polarity only flips on a header or
 * terminator whose LC passes its parity. The polarity found is kept
 * for the next calls.
 */
static int dmr_data_ok(size_t at, int flip, int strict)
{
    uint8_t d[DMR_BURST_DIBITS];
    uint8_t bits[DMR_BURST_BITS];
    uint8_t info[12];
    uint8_t cc;
    uint8_t dt;
    dmr_lc lc;
    unsigned i;
    int e;

    for (i = 0; i < DMR_BURST_DIBITS; i++)
        d[i] = (uint8_t) (dmr_db[at + i] ^ (flip ? 2u : 0u));
    dmr_dibits_to_bits(d, DMR_BURST_DIBITS, bits);
    e = dmr_slot_type_get(bits, &cc, &dt);
    if (e < 0 || e > 2)
        return 0;
    if (!strict)
        return 1;
    if (dt != DMR_DT_LC_HEADER && dt != DMR_DT_TERMINATOR)
        return 0;
    (void) dmr_bptc_get(bits, info);
    return dmr_full_lc_get(info, (dt == DMR_DT_LC_HEADER)
                                 ? DMR_MASK_LC_HEADER
                                 : DMR_MASK_TERMINATOR, &lc) == 0;
}

/*
 * Whether the burst at dmr_db[at], every symbol negated, has a slot type
 * without a single bit error and a data type in use: about one voice
 * burst in 100 000 passes this by chance.
 */
static int dmr_data_clean(size_t at)
{
    uint8_t d[DMR_BURST_DIBITS];
    uint8_t bits[DMR_BURST_BITS];
    uint8_t cc;
    uint8_t dt;
    unsigned i;

    for (i = 0; i < DMR_BURST_DIBITS; i++)
        d[i] = (uint8_t) (dmr_db[at + i] ^ 2u);
    dmr_dibits_to_bits(d, DMR_BURST_DIBITS, bits);
    return dmr_slot_type_get(bits, &cc, &dt) == 0 && dt <= DMR_DT_IDLE;
}

/*
 * A sync at dmr_db[at] (burst at at - DMR_SYNC_AT) worth locking on,
 * in the current polarity unless *flip is set on return.
 */
static int dmr_lock_sync(size_t at, int *flip)
{
    uint8_t neg[DMR_SYNC_DIBITS];
    size_t burst = at - DMR_SYNC_AT;
    unsigned i;
    int s;

    *flip = 0;
    for (i = 0; i < DMR_SYNC_DIBITS; i++)
        neg[i] = (uint8_t) (dmr_db[at + i] ^ 2u);
    s = dmr_sync_match(neg, 4, NULL);
    if (s != DMR_SYNC_NONE && !dmr_sync_is_voice(s) &&
        dmr_data_ok(burst, 1, 1)) {
        *flip = 1;
        return s;
    }
    s = dmr_sync_match(dmr_db + at, 4, NULL);
    /*
     * Auto: a voice sync whose burst, negated, has a clean slot type is
     * an idle (or other data) burst received upside down. Taken as a
     * voice burst it held Auto on the idle slot, its call never heard,
     * whenever the polarity was the other one (Auto starts each search
     * in the normal one). It turns the polarity.
     */
    if (auto_on && s != DMR_SYNC_NONE && dmr_sync_is_voice(s) &&
        dmr_data_clean(burst)) {
        *flip = 1;
        return s + 1;
    }
    if (s != DMR_SYNC_NONE) {
        if (dmr_sync_is_voice(s) || dmr_data_ok(burst, 0, 0))
            return s;
        /*
         * Auto: a data sync without a slot type may be a voice sync
         * received upside down. Found again a superframe (360 ms)
         * later, it is: a hotspot's call entered late, with nothing
         * but its fill in the other slot, was otherwise never heard.
         */
        if (auto_on) {
            uint32_t pos = dmr_sym - (uint32_t) dmr_dn + (uint32_t) at;
            /* One candidate a slot: a hotspot's fill shows such a sync */
            int slot = (int) (((pos + DMR_SLOT_DIBITS / 2) /
                               DMR_SLOT_DIBITS) & 1u);
            uint32_t gap = pos - dmr_inv_cand[slot];

            if (dmr_inv_cand[slot] != 0 &&
                gap >= 6 * DMR_FRAME_DIBITS - 1 &&
                gap <= 6 * DMR_FRAME_DIBITS + 1) {
                dmr_inv_cand[0] = dmr_inv_cand[1] = 0;
                *flip = 1;
                return s - 1;
            }
            if (gap != 0 && (dmr_inv_cand[slot] == 0 ||
                             gap > 6 * DMR_FRAME_DIBITS + 1))
                dmr_inv_cand[slot] = pos ? pos : 1;
        }
    }
    return DMR_SYNC_NONE;
}

static void dmr_drop(size_t n)
{
    if (n > dmr_dn)
        n = dmr_dn;
    memmove(dmr_db, dmr_db + n, dmr_dn - n);
    dmr_dn -= n;
}

static void dmr_flip_all(void)
{
    size_t i;

    for (i = 0; i < dmr_dn; i++)
        dmr_db[i] ^= 2u;
    dmr_inv ^= 2u;
}

/*
 * Gate the demodulator on the followed slot. The first and last few
 * symbols are left out: the matched filter there also spans the other
 * slot, which may be noise, and noise in the timing loop's integral
 * moved the symbol clock by a symbol within a few bursts.
 */
static void dmr_gate(void)
{
    uint32_t first = dmr_sym - (uint32_t) dmr_dn + DMR_LEAD;

    if (dmr_rxm.gate_period == 0) {
        /* Until the other slot is measured, take it for noise. */
        dmr_rxm.gate_hold = true;
        dmr_rxm.fit_other = dmr_rxm.outer;
    }
    dmr_rxm.gate_start = first + 4u;
    dmr_rxm.gate_len = DMR_BURST_DIBITS - 8;
    dmr_rxm.gate_period = DMR_FRAME_DIBITS;
}

/*
 * Hold the levels outside the followed slot only when the other slot
 * is noise (a radio keying 30 ms of 60). A hotspot or a repeater fills
 * it with modulation, and the levels following every symbol track the
 * receiver's high-pass better.
 */
static void dmr_gate_hold_update(void)
{
    int32_t noisy = dmr_rxm.fit_other * 8 > dmr_rxm.outer;

    if (noisy != (int32_t) dmr_rxm.gate_hold)
        dmr_rxm.gate_hold = noisy != 0;
}

static void pull_dmr(rtxStatus_t *status)
{
    for (;;) {
        int sync = DMR_SYNC_NONE;
        int inv = 0;

        if (!dmr_track) {
            size_t p;
            size_t first = DMR_LEAD + DMR_SYNC_AT;

            /*
             * The CACH in front of the burst says its timeslot. Keep at
             * least one full 60 ms frame so both slots stay visible: a
             * window of one slot alone left RX stuck on the wrong TS.
             */
            if (dmr_dn < DMR_CACH_DIBITS + DMR_BURST_DIBITS)
                return;
            for (p = DMR_CACH_DIBITS + DMR_SYNC_AT;
                 p + DMR_BURST_DIBITS - DMR_SYNC_AT <= dmr_dn; ) {
                sync = dmr_lock_sync(p, &inv);
                if (sync != DMR_SYNC_NONE) {
                    dmr_d_found++;
                    size_t burst = p - DMR_SYNC_AT;

                    if (inv)
                        dmr_flip_all();
                    if (dmr_on_slot(status, burst, sync))
                        break;
                    if (inv)
                        dmr_flip_all();
                    /*
                     * Wrong timeslot (direct TS sync or CACH). Skip this
                     * 30 ms slot so the other one can be searched; leaving
                     * the rejected burst in a one-slot keep window locked
                     * acquisition on the idle filler forever. Leave
                     * DMR_CACH_DIBITS in front of the next burst so its
                     * sync stays at the first search index (66).
                     */
                    {
                        size_t next = burst + DMR_SLOT_DIBITS;

                        if (next <= dmr_dn && next >= DMR_CACH_DIBITS)
                            dmr_drop(next - DMR_CACH_DIBITS);
                        else if (burst + 1 <= dmr_dn)
                            dmr_drop(burst + 1);
                        else
                            dmr_drop(dmr_dn);
                    }
                    sync = DMR_SYNC_NONE;
                    p = DMR_CACH_DIBITS + DMR_SYNC_AT;
                    continue;
                }
                p++;
            }
            if (p + DMR_BURST_DIBITS - DMR_SYNC_AT > dmr_dn) {
                /* A sync may still start in the last full frame. */
                size_t keep = DMR_CACH_DIBITS + DMR_FRAME_DIBITS;

                if (dmr_dn > keep)
                    dmr_drop(dmr_dn - keep);
                return;
            }
            dmr_drop(p - first);
            dmr_track = 1;
            dmr_seen = 0;
            dmr_miss = 0;
            dmr_sf = -1;
            dmr_d_sync = sync;
            dmr_rxm.onset_reacquire = false;
            dmr_gate();
        }
        if (!dmr_seen) {
            int shift = 0;
            int r;

            if (dmr_dn < 2 * DMR_LEAD + DMR_BURST_DIBITS)
                return;
            /* A header read upside down: the polarity was wrong. */
            sync = dmr_lock_sync(DMR_LEAD + DMR_SYNC_AT, &inv);
            if (sync != DMR_SYNC_NONE && inv)
                dmr_flip_all();
            else
                sync = dmr_sync_match(dmr_db + DMR_LEAD + DMR_SYNC_AT, 8,
                                      NULL);
            if (sync == DMR_SYNC_NONE) {
                int s;

                /* The symbol clock slipped by one. */
                for (s = -1; s <= 1; s += 2) {
                    int k = dmr_sync_match(dmr_db + DMR_LEAD + DMR_SYNC_AT
                                           + s, 4, NULL);

                    if (k != DMR_SYNC_NONE) {
                        sync = k;
                        shift = s;
                        dmr_d_resync++;
                        break;
                    }
                }
                if (shift == 0)
                    sync = DMR_SYNC_NONE;
            }
            if (shift > 0) {
                dmr_drop((size_t) shift);
            } else if (shift < 0) {
                memmove(dmr_db + 1, dmr_db, dmr_dn);
                dmr_dn++;
            }
            if (shift != 0)
                dmr_gate();
            {
                /* Bursts B to F of a superframe carry no sync. */
                int want = dmr_sf < 0 || dmr_sf == 5;

                r = dmr_burst(status, dmr_db + DMR_LEAD, sync);
                if (sync == DMR_SYNC_NONE || dmr_sync_is_voice(sync))
                    dmr_idle_run = 0;
                else if (auto_on && dmr_idle_run > 0)
                    auto_hint = 1;  /* FM waits */
                if (sync != DMR_SYNC_NONE)
                    dmr_miss = 0;
                else if (want)
                    dmr_miss += (dmr_sf >= 0) ? 4 : 1;
            }
            if (r > 0) {
                locked = 1;
                dmr_rxm.onset_reacquire = false;
            }
            /*
             * Auto follows whichever slot it found first, mostly the
             * one without a call: a repeater sends idle bursts there,
             * a sync in each, where the call has one in six bursts.
             * That slot was followed for ever and the call was never
             * heard. A burst with a data sync that is no call moves
             * Auto to the other slot.
             */
            if (auto_on && r == 0 && sync != DMR_SYNC_NONE &&
                !dmr_sync_is_voice(sync))
                dmr_hop = 1;
            dmr_seen = 1;
            dmr_gate_hold_update();
            if (r == 2) {
                dmr_lose();
                dmr_drop(DMR_LEAD + DMR_BURST_DIBITS);
                continue;
            }
            /*
             * Three superframes without their sync (about a second), or
             * twelve bursts without any outside a call: the call is gone.
             */
            if (dmr_miss >= 12) {
                dmr_call_end("call lost");
                dmr_lose();
                dmr_drop(DMR_LEAD + DMR_BURST_DIBITS);
                continue;
            }
        }
        if (dmr_hop) {
            if (dmr_dn < DMR_SLOT_DIBITS + DMR_LEAD + DMR_BURST_DIBITS)
                return;
            dmr_drop(DMR_SLOT_DIBITS);
            dmr_hop = 0;
            dmr_seen = 0;
            dmr_sf = -1;
            dmr_miss = 0;
            dmr_vsync_run = 0;
            dmr_elc.state = 0;
            if (dmr_heard_ts >= 0)
                dmr_heard_ts ^= 1;
            /* The levels of the new slot, from the start */
            dmr_rxm.gate_period = 0;
            dmr_gate();
            continue;
        }
        if (dmr_dn < DMR_FRAME_DIBITS + DMR_LEAD + DMR_BURST_DIBITS)
            return;
        dmr_drop(DMR_FRAME_DIBITS);
        dmr_seen = 0;
    }
}
#endif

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
    take_voice(MBE_PLUS, frame.voice);
    drop_front((size_t) at + 96u * (size_t) sps);
    locked = 1;
    return 1;
}

void dv_link_reset(int new_kind, int rate)
{
    pthread_mutex_lock(&enc_lock);
    enc_gen++;
    kind = new_kind;
    sym_rate = rate;
    rx_n = 0;
    locked = 0;
    cursor = 0;
    dstar_scanned = 0;
    header_sent = 0;
    nxdn_part = 0;
    nxdn_src_rx = 0;
    nxdn_dst_rx = 0;
    nxdn_l3_reset(&nx_l3);
    pcm_n = 0;
    pcm_r = 0;
    nxdn_hdr_left = 0;
    nxdn_closing = 0;
    nxdn_rel_sent = 0;
    nxdn_pend_n = 0;
    nxdn_pend_r = 0;
    nxdn_mic_n = 0;
    nxdn_txq_r = 0;
    nxdn_txq_n = 0;
    nxdn_hdr_done = 0;
    slow_n = 0;
    dstar_n = 0;
    dstar_tx_n = 0;
    dstar_tx_i = 0;
    dstar_ready = 0;
    dstar_mic_n = 0;
    dstar_txq_r = 0;
    dstar_txq_n = 0;
    dstar_closing = 0;
    dstar_done = 0;
    ds_err = 0;
    ds_adj = 0;
    ds_clk = (int64_t) 2 << 16;
    ds_samp = 0;
    ds_dc = 0;
    ds_prev = 0;
    ds_have_prev = 0;
    ds_bn = 0;
    ds_in_voice = 0;
    ds_pol = 0;
    ds_fr = 0;
    ds_off = 0;
    ds_missed = 0;
    ds_msg_have = 0;
    dstar_slow_reset();
    ds_pend_n = 0;
    ds_pend_r = 0;
    memset(ds_hist, 0, sizeof(ds_hist));
    memset(ds_ring, 0, sizeof(ds_ring));
    memset(ds_bits, 0, sizeof(ds_bits));
    rx_invert = 0;
    meta_tick = 0;
    gmsk_tx_reset();
    fsk4_tx_reset();
    nxdn_mod_init(&nx_tx, (23000 * 256) / 2400);
    /*
     * Flat TX still has a mild high-pass in the codec path. Without
     * this inverse the FACCH header survives and the voice stream
     * dies — the same pattern DM32 saw at ~40 Hz.
     */
    nxdn_hpf_inverse_init(&nx_tx.pre, 40, NXDN_TX_LEAK);
    nxdn_demod_init(&nx_rxm);
    nxdn_mod_init(&dpmr_txm, (23000 * 256) / 2400);
    /* Root-raised cosine 0.2 as clause 14.2.2.2 asks, not NXDN's pulse */
    nxdn_mod_set_pulse(&dpmr_txm, dpmr_tx_pulse_rows());
    nxdn_hpf_inverse_init(&dpmr_txm.pre, 40, NXDN_TX_LEAK);
    dpmr_mic_n = 0;
    dpmr_txq_r = 0;
    dpmr_txq_n = 0;
    dpmr_fn = 0;
    dpmr_hdr_done = 0;
    dpmr_closing = 0;
    dpmr_done = 0;
    /*
     * No RX high-pass inverse: on the C62 flat path it lifts the
     * squelch noise below 40 Hz up to 32x, and the offset it leaves
     * after the noise (+-12000 against +-2000 of signal) keeps the
     * level tracker and the onset detector from locking. On a real
     * capture, frames decoded went from 0-1 to 3-7 of ~11 without it.
     */
    /*
     * Open-squelch noise is louder than +-1050 Hz of NXDN deviation.
     * Without this the level tracker stays on the noise and every
     * symbol of the carrier is sliced as an inner level.
     */
    nx_rxm.onset_reacquire = true;
    nx_quiet = 0;
    nx_dn = 0;
    nx96 = 0;
#ifdef DV_NX96
    nx96 = (new_kind == DV_KIND_NXDN && rate == 4800);
    ysf_demod_init(&nx96_rxm);
    nx96_rxm.onset_reacquire = true;
    ysf_mod_init(&nx96_txm, NX96_TX_GAIN);
    ysf_hpf_inverse_init(&nx96_txm.pre, 40, YSF_TX_LEAK);
    nx96_phase = 0;
#endif
    /* 12.5 kHz shares the 6.25 kHz soft path: queues, vocoder, frames. */
    nx_soft = (new_kind == DV_KIND_NXDN && (rate <= 2400 || nx96));
    auto_on = (new_kind == DV_KIND_AUTO);
    auto_lock = -1;
    auto_fm = 0;
#if defined(CONFIG_DVAUTO) && defined(CONFIG_YSF)
    auto_m17_sr = 0;
    auto_m17_n = 0;
    auto_m17_at = 0;
    auto_m17_word = 0;
    auto_m17_run = 0;
    auto_m17 = 0;
#endif
#ifdef AUTO_P25
    auto_p25_n = 0;
    auto_p25_run = 0;
    auto_p25 = 0;
    auto_p25_hint = 0;
    if (new_kind == DV_KIND_AUTO)
        p25Demod_init(&auto_p25_rxm, auto_p25_sync, auto_p25_symbol, NULL);
#endif
#ifdef CONFIG_YSF
    ysf_mod_init(&ysf_txm, YSF_TX_GAIN);
    /*
     * Root-raised cosine 0.2, as MMDVM's YSFTX sends to Yaesu radios:
     * MMDVM and dsd-fme receive C4FM through the matching root-raised
     * cosine. The NXDN pulse (RRC x sin(x)/x) left them an eye with
     * intersymbol interference near half the level step.
     */
    ysf_mod_set_pulse(&ysf_txm, YSF_PULSE_RRC);
    ysf_hpf_inverse_init(&ysf_txm.pre, 40, YSF_TX_LEAK);
    ysf_demod_init(&ysf_rxm);
    /*
     * No RX high-pass inverse, as for NXDN (98d0b2a3): on the flat
     * receive path it lifts the squelch noise below 40 Hz and the
     * offset it leaves keeps the level tracker from locking.
     */
    ysf_rxm.onset_reacquire = true;
    /*
     * Timing and levels taken again from each frame sync. Auto keeps the
     * receiver it was validated with: its dibits also feed the M17 search.
     */
    if (new_kind == DV_KIND_YSF)
        ysf_demod_aid_init(&ysf_rxm);
    ysf_inv = 0;
    ysf_quiet = 0;
    ysf_dn = 0;
    ysf_slot_n = 0;
    ysf_slot_r = 0;
    ysf_mic_n = 0;
    ysf_closing = 0;
    ysf_done = 0;
    ysf_quieted = 0;
    ysf_fn = 0;
    ysf_narrow_applied = -1;
    ysf_txq_r = 0;
    ysf_txq_n = 0;
    if (new_kind == DV_KIND_YSF || new_kind == DV_KIND_AUTO)
        ysf_vw_prepare();
    ysf_hdr_done = 0;
    ysf_hdr_left = 0;
    ysf_who[0] = '\0';
#endif
#ifdef CONFIG_DMR
    ysf_mod_init(&dmr_txm, DMR_TX_GAIN);
    /* DMR's root-raised cosine, not the C4FM pulse (RRC x sin(x)/x) */
    ysf_mod_set_pulse(&dmr_txm, YSF_PULSE_DMR);
    ysf_hpf_inverse_init(&dmr_txm.pre, 40, YSF_TX_LEAK);
    ysf_demod_init(&dmr_rxm);
    dmr_rxm.onset_reacquire = true;
    dmr_rxm.onset_keep_grid = true;
    dmr_rxm.track_drift = true;
    dmr_dn = 0;
    dmr_inv = 0;
    dmr_sym = 0;
    dmr_lose();
    dmr_pend_n = 0;
    dmr_pend_r = 0;
    dmr_mic_n = 0;
    dmr_txq_r = 0;
    dmr_txq_n = 0;
    dmr_hdr_left = 0;
    dmr_term_left = 0;
    dmr_closing = 0;
    dmr_done = 0;
    dmr_tx_n = 0;
#endif
#ifdef DV_P25
    ysf_mod_init(&p25_txm, P25_TX_GAIN);
    /*
     * P25's raised cosine x x/sin(x): its receivers integrate over a
     * symbol. The C4FM pulse (RRC x sin(x)/x) closed their eye.
     */
    ysf_mod_set_pulse(&p25_txm, YSF_PULSE_P25);
    ysf_hpf_inverse_init(&p25_txm.pre, 40, YSF_TX_LEAK);
    p25_mic_n = 0;
    p25_hold_n = 0;
    p25_voice_ready = 0;
    p25_sym_n = 0;
    p25_sym_i = 0;
    p25_next = 1;
    p25_term = 0;
    p25_last = 0;
    p25_closing = 0;
    p25_done = 0;
    if (new_kind == DV_KIND_P25) {
        static int silence_done;

        /* The encoder and the silence frame, receiving, as for C4FM */
        if (mbe_prepare_imbe_vw() == 0 && !silence_done) {
            int16_t z[MBE_PCM];

            memset(z, 0, sizeof(z));
            if (mbe_encode_imbe_p25(z, p25_silence) == 0)
                silence_done = 1;
        }
    }
#endif
    pthread_mutex_unlock(&enc_lock);
}

int dv_link_sample_rate(int mode_kind)
{
    if (mode_kind == DV_KIND_NXDN && (sym_rate <= 2400 || nx96))
        return 8000;
    if (mode_kind == DV_KIND_YSF || mode_kind == DV_KIND_DMR ||
        mode_kind == DV_KIND_P25)
        return 8000;
    if (mode_kind == DV_KIND_DSTAR || mode_kind == DV_KIND_AUTO)
        return 8000;
    return 48000;
}

int dv_link_tx_sample_rate(int mode_kind)
{
    /* D-STAR: 48 kHz GMSK. dPMR: the 8 kHz NXDN 6.25 kHz modulator. */
    if (mode_kind == DV_KIND_DSTAR)
        return 48000;
    if (mode_kind == DV_KIND_DPMR)
        return 8000;
    return dv_link_sample_rate(mode_kind);
}

static void rx_kind(const int16_t *samples, size_t n, rtxStatus_t *status)
{
    size_t guard = 0;

    if (samples == NULL || status == NULL || n == 0)
        return;
    /* P25 is received by OpMode_P25: here it only transmits. */
    if (kind == DV_KIND_P25)
        return;

    /*
     * Drop the callsign soon after the last good frame so the
     * frequency comes back. Voice decode is not part of this path.
     */
    /*
     * locked alone also times out: a frame that set it without text
     * (C4FM with another DG-ID) kept the green LED and the receive
     * state up after the carrier ended, until a key or a new call.
     */
    if ((status->dv_synced || locked) && meta_tick != 0
        && getTick() - meta_tick > 300) {
        status->dv_synced = 0;
        status->dv_rx[0] = '\0';
        dstar_clear_fields(status);
        /* The next frames are another call: no ID or alias kept. */
        nxdn_l3_reset(&nx_l3);
        status->nxdn_alias[0] = '\0';
        locked = 0;
        ysf_rej = 0;
        ds_in_voice = 0;
        dstar_slow_reset();
        ds_bn = 0;
        ds_fr = 0;
#ifdef CONFIG_YSF
        ysf_who[0] = '\0';
#endif
#ifdef CONFIG_DMR
        if (kind == DV_KIND_DMR && dmr_track) {
            dmr_call_end("call lost");
            dmr_lose();
        }
#endif
    }

    /* One slot here so the speaker opens even if the worker is late. */
    if (nx_soft && nxdn_pend_n > 0 && pcm_n < 4) {
        take_voice(MBE_PLUS, nxdn_pend[nxdn_pend_r]);
        nxdn_pend_r = (nxdn_pend_r + 1) % NX_RX_RING;
        nxdn_pend_n--;
    }
#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF)
        ysf_emit_one();
#endif

#ifdef DV_NX96
    if (nx96) {
        uint8_t got[256];
        size_t produced;
        size_t i;

        produced = ysf_demod_samples(&nx96_rxm, samples, n, got,
                                     sizeof(got));
        for (i = 0; i < produced; i++) {
            if (nx_dn >= sizeof(nx_db)) {
                memmove(nx_db, nx_db + 192, nx_dn - 192);
                nx_dn -= 192;
            }
            nx_db[nx_dn++] = got[i];
        }
        nx_quiet += (uint32_t) produced;
        while (pull_nxdn(status))
            ;
        /* pull_nxdn clears nx_quiet on a good frame. */
        if (nx_quiet == 0)
            nx96_rxm.onset_reacquire = false;
        else if (!nx96_rxm.onset_reacquire &&
                 nx_quiet > NX96_REACQ_SYMBOLS)
            nx96_rxm.onset_reacquire = true;
        return;
    }
#endif

    if (nx_soft) {
        uint8_t got[256];
        size_t produced;
        size_t i;

        produced = nxdn_demod_samples(&nx_rxm, samples, n, got,
                                      sizeof(got));
        for (i = 0; i < produced; i++) {
            if (nx_dn >= sizeof(nx_db)) {
                memmove(nx_db, nx_db + 192, nx_dn - 192);
                nx_dn -= 192;
            }
            nx_db[nx_dn++] = got[i];
        }
        nx_quiet += (uint32_t) produced;
        while (pull_nxdn(status))
            ;
        /*
         * The first good frame turns the onset check off and nothing
         * turned it back on: after the first call the level tracker
         * settled on the open-squelch noise (about 7x the signal) and
         * every later call was sliced as inner levels, so nothing more
         * was received until the mode was reset. On a real capture
         * played as three calls: 8 0 0 frames before, 8 9 8 after.
         */
        if (!nx_rxm.onset_reacquire && nx_quiet > NX_REACQ_SYMBOLS)
            nx_rxm.onset_reacquire = true;
        return;
    }

#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF) {
        uint8_t got[256];
        size_t produced;
        size_t i;

        /* The next sync should have come: take one anywhere */
        if (ysf_rxm.sync_aid && ysf_quiet > YSF_FRAME_DIBITS)
            ysf_rxm.sync_free = true;
        produced = ysf_demod_samples(&ysf_rxm, samples, n, got,
                                     sizeof(got));
        /* A sync decided again from its first symbol replaces these */
        ysf_dn -= (ysf_rxm.sync_redo < ysf_dn) ? ysf_rxm.sync_redo : ysf_dn;
        for (i = 0; i < produced; i++) {
            if (ysf_dn >= sizeof(ysf_db)) {
                memmove(ysf_db, ysf_db + 240, ysf_dn - 240);
                ysf_dn -= 240;
            }
            ysf_db[ysf_dn++] = (uint8_t) (got[i] ^ ysf_inv);
#ifdef CONFIG_DVAUTO
            if (auto_on)
                auto_m17_dibit(got[i]);
#endif
        }
        ysf_quiet += (uint32_t) produced;
        while (pull_ysf(status))
            ;
        /* As for NXDN: acquire the next call again. */
        if (!ysf_rxm.onset_reacquire && ysf_quiet > YSF_REACQ_SYMBOLS) {
            ysf_rxm.onset_reacquire = true;
#if defined(PLATFORM_C62)
            if (ysf_d_ok || ysf_d_fich || ysf_d_dgid)
                printf("dv rx: C4FM call end: frames %u (voice %u), FICH"
                       " failed %u, other DG-ID %u; last DT %u FN %u FT %u"
                       " DG-ID %u\n", ysf_d_ok, ysf_d_voice, ysf_d_fich,
                       ysf_d_dgid, ysf_d_dt, ysf_d_fn, ysf_d_ft, ysf_d_sc);
#endif
            ysf_d_ok = ysf_d_fich = ysf_d_dgid = ysf_d_voice = 0;
        }
        return;
    }
#endif

#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR) {
        uint8_t got[256];
        size_t produced;
        size_t i;

        dmr_emit_one();
        produced = ysf_demod_samples(&dmr_rxm, samples, n, got,
                                     sizeof(got));
        for (i = 0; i < produced; i++) {
            if (dmr_dn >= sizeof(dmr_db)) {
                /* Never while following: pull_dmr keeps it short. */
                dmr_drop(DMR_FRAME_DIBITS);
                if (dmr_track)
                    dmr_lose();
            }
            dmr_db[dmr_dn++] = (uint8_t) (got[i] ^ dmr_inv);
            dmr_sym++;
        }
        pull_dmr(status);
        return;
    }
#endif

    /*
     * 4800 bit/s at 8 kHz is the same clock as C4FM. The bit centre
     * follows the 1010 preamble. A fixed 48 kHz slice never made
     * the header CRC, so the radio showed no reception.
     */
    if (kind == DV_KIND_DSTAR) {
        dstar_emit_one();
        dstar8_push(samples, n);
        dstar8_rx(status);
        return;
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
        {
            static struct dcBlock dcb;

            /* Same DC removal the M17 demodulator applies. */
            dsp_removeDcOffset(&dcb, rx + rx_n, take);
        }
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

    guard = 0;
    while (guard < 4) {
        int hit = (kind == DV_KIND_NXDN) ? pull_nxdn(status)
                                         : pull_dpmr(status);
        if (!hit)
            break;
        guard++;
    }
}

#ifdef CONFIG_DVAUTO
/*
 * FM out of the flat (discriminator) samples, at 8 kHz: 4th-order
 * Butterworth high-pass at 300 Hz for the sub-audio tones, 750 us
 * de-emphasis (unity at 1 kHz) and a 2.8 kHz low-pass.
 */
#define AUTO_FM_HOLD_MS 300
#define AUTO_FM_GAIN    1.5f
#define AUTO_QUIET_MS   300
#define AUTO_STALE_MS   3000

struct auto_bq
{
    float b0, b1, b2, a1, a2;
    float x1, x2, y1, y2;
};

static struct auto_bq auto_hp1 = { 0.811225f, -1.622450f, 0.811225f,
                                   -1.599722f, 0.645178f, 0, 0, 0, 0 };
static struct auto_bq auto_hp2 = { 0.905311f, -1.810621f, 0.905311f,
                                   -1.785257f, 0.835986f, 0, 0, 0, 0 };
static struct auto_bq auto_lp = { 0.504999f, 1.009999f, 0.504999f,
                                  0.747787f, 0.272210f, 0, 0, 0, 0 };
static float    auto_de;
static int16_t  auto_acc[MBE_PCM];
static size_t   auto_acc_n;
static int      auto_sql;
static long long auto_sql_tick;
static long long auto_quiet_tick;
#if defined(PLATFORM_C62)
static int32_t  auto_pk_in;
static int32_t  auto_pk_out;
static long long auto_pk_tick;
#endif

static float auto_bq_run(struct auto_bq *f, float x)
{
    float y = f->b0 * x + f->b1 * f->x1 + f->b2 * f->x2
              - f->a1 * f->y1 - f->a2 * f->y2;

    f->x2 = f->x1;
    f->x1 = x;
    f->y2 = f->y1;
    f->y1 = y;
    return y;
}

static void auto_bq_clear(struct auto_bq *f)
{
    f->x1 = f->x2 = f->y1 = f->y2 = 0;
}

static void auto_fm_reset(void)
{
    auto_bq_clear(&auto_hp1);
    auto_bq_clear(&auto_hp2);
    auto_bq_clear(&auto_lp);
    auto_de = 0;
    auto_acc_n = 0;
}

static void auto_fm_play(const int16_t *samples, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        float v = auto_bq_run(&auto_hp1, (float) samples[i]);
        int32_t out;

        v = auto_bq_run(&auto_hp2, v);
        auto_de += 0.153381f * (v - auto_de);
        v = auto_bq_run(&auto_lp, auto_de * 4.699f) * AUTO_FM_GAIN;
        out = (int32_t) v;
        if (out > 32767)
            out = 32767;
        if (out < -32767)
            out = -32767;
#if defined(PLATFORM_C62)
        if (samples[i] > auto_pk_in || -samples[i] > auto_pk_in)
            auto_pk_in = samples[i] < 0 ? -samples[i] : samples[i];
        if (out > auto_pk_out || -out > auto_pk_out)
            auto_pk_out = out < 0 ? -out : out;
#endif
        auto_acc[auto_acc_n++] = (int16_t) out;
        if (auto_acc_n == MBE_PCM) {
            auto_acc_n = 0;
            if (pcm_n < 4) {
                memcpy(pcm_q[(pcm_r + pcm_n) & 3], auto_acc,
                       sizeof(auto_acc));
                pcm_n++;
            }
        }
    }
#if defined(PLATFORM_C62)
    if (getTick() - auto_pk_tick >= 1000) {
        auto_pk_tick = getTick();
        printf("dv auto: FM peak in %ld out %ld\n", (long) auto_pk_in,
               (long) auto_pk_out);
#ifdef CONFIG_DMR
        /* What the DMR receiver saw meanwhile, for a call taken as FM */
        printf("dv auto: DMR syncs %u, onsets %lu, drift %ld, fit %ld/%ld,"
               " %s\n", dmr_d_found, (unsigned long) dmr_rxm.onsets,
               (long) dmr_rxm.gate_drift, (long) dmr_rxm.fit,
               (long) dmr_rxm.outer, dmr_inv ? "inverted" : "normal");
        dmr_d_found = 0;
        dmr_rxm.onsets = 0;
#endif
#ifdef AUTO_P25
        /* As for DMR; level, DC and sense are those of the last sync */
        printf("dv auto: P25 syncs %u, NID ok %u, NAC %03x, level %d,"
               " DC %d, %s\n", auto_p25_syncs, auto_p25_nids,
               (unsigned) auto_p25_nac, (int) auto_p25_rxm.level,
               (int) auto_p25_rxm.dc,
               auto_p25_rxm.inverted ? "inverted" : "normal");
        auto_p25_syncs = 0;
        auto_p25_nids = 0;
#endif
        auto_pk_in = 0;
        auto_pk_out = 0;
    }
#endif
}

/* Carrier above the squelch level, with the FM mode's hysteresis. */
static int auto_carrier(const rtxStatus_t *status)
{
    rssi_t sql = sLevelToRssi(status->sqlLevel);
    rssi_t rssi = rtx_getRssi();

    if (!auto_sql && rssi > sql + 1)
        auto_sql = 1;
    else if (auto_sql && rssi < sql - 1)
        auto_sql = 0;
    return auto_sql;
}

/* Whether the receiver followed still has a call or voice to play. */
static int auto_busy(const rtxStatus_t *status)
{
    long long now = getTick();

    if ((locked || status->dv_synced) &&
        (meta_tick != 0 && now - meta_tick < AUTO_STALE_MS))
        return 1;
    /* Only the followed mode: the others may hold frames from the scan. */
    if (pcm_n > 0)
        return 1;
    if (kind == DV_KIND_NXDN)
        return nxdn_pend_n > 0;
    if (kind == DV_KIND_DSTAR)
        return ds_pend_n > 0;
    if (kind == DV_KIND_YSF)
        return ysf_slot_n > 0;
    return dmr_pend_n > 0;
}

/*
 * Whether the receiver just run has a call. A DMR voice sync alone is
 * not enough: its symbols are all outer ones, so D-STAR (two levels
 * only) or FM voice match one within the four errors allowed about
 * every second. DMR needs a call LC (header, or embedded LC), or its
 * voice sync found again twice where the superframe puts it: a false
 * sync is not followed by another exactly 360 ms later.
 */
static int auto_confirmed(const rtxStatus_t *status)
{
    /*
     * D-STAR: a header, or after a late entry the next data sync too.
     * Late entry alone locked on noise about once in two minutes.
     */
    if (kind == DV_KIND_DSTAR)
        return (status->dv_synced && status->dv_rx[0] != '\0') ||
               (ds_in_voice && ds_fr > 21u && ds_missed == 0);
    /* DMR without a call: a repeater's idle bursts and CSBKs */
    if (kind == DV_KIND_DMR && dmr_idle_run >= DMR_IDLE_RUN)
        return 1;
    if (!locked && !status->dv_synced)
        return 0;
    if (kind == DV_KIND_DMR)
        return dmr_have_lc || dmr_vsync_run >= 2;
    return 1;
}

/*
 * The mode heard last on this frequency, kept between calls: its audio
 * starts on its first sync, without waiting for the confirmation the
 * other modes need, and what it carried (colour code, slot, talkgroup,
 * RAN, DG-ID, repeaters) lets the radio answer and save the channel.
 */
#define AUTO_LAST_FM    99
#define AUTO_LAST_M17   98
#define AUTO_LAST_P25   97
#define AUTO_DIG_MS     500   /* FM waits this long without a sync */
#define AUTO_FM_FAST_MS 100   /* carrier needed when FM was heard last */
#define AUTO_FM_SURE_MS 1000  /* FM this long becomes the mode heard */

static int         auto_last = -1;
static dvAutoDet_t auto_det;
static long long   auto_dig_tick;
static long long   auto_fm_tick;

/* Note what the mode followed carries, to answer it. */
static void auto_capture(int k, const rtxStatus_t *status)
{
    dvAutoDet_t d;

    if (auto_last == k)
        d = auto_det;
    else
        memset(&d, 0, sizeof(d));
    d.freq = status->rxFrequency;
    switch (k) {
    case DV_KIND_DSTAR:
        d.heard = DV_HEARD_DSTAR;
        if (ds_hdr_rx) {
            /*
             * Heard from a repeater output, gateway first: answer to
             * the module through the gateway, as a station heard
             * going to the repeater does.
             */
            if (ds_rpt1_rx[7] == 'G' && ds_rpt2_rx[7] != 'G') {
                memcpy(d.dstar_rpt1, ds_rpt2_rx, 8);
                memcpy(d.dstar_rpt2, ds_rpt1_rx, 8);
            } else {
                memcpy(d.dstar_rpt1, ds_rpt1_rx, 8);
                memcpy(d.dstar_rpt2, ds_rpt2_rx, 8);
            }
        }
        break;
    case DV_KIND_NXDN:
        d.heard = DV_HEARD_NXDN;
        d.nxdn_ran = nxdn_ran_rx;
        if (nxdn_dst_rx != 0)
            d.nxdn_dst = nxdn_dst_rx;
        break;
    case DV_KIND_YSF:
        d.heard = DV_HEARD_YSF;
        d.ysf_dgid = ysf_d_sc;
        break;
    case DV_KIND_DMR:
        d.heard = DV_HEARD_DMR;
        if (dmr_have_lc) {
            int priv = dmr_rx_lc.flco == DMR_FLCO_PRIVATE;

            /* A private call is answered to its caller. */
            d.dmr_tg = priv ? dmr_rx_lc.src : dmr_rx_lc.dst;
            d.dmr_flags = (uint8_t) (0x80u | (dmr_d_cc & 15u) |
                                     (priv ? 0x10u : 0u) |
                                     (dmr_heard_ts == 0 ? 0x20u : 0u));
        }
        break;
    case AUTO_LAST_FM:
        d.heard = DV_HEARD_FM;
        break;
    case AUTO_LAST_M17:
        d.heard = DV_HEARD_M17;
        break;
#ifdef AUTO_P25
    case AUTO_LAST_P25:
        d.heard = DV_HEARD_P25;
        d.p25_nac = auto_p25_nac;
        break;
#endif
    default:
        return;
    }
    auto_det = d;
    auto_last = k;
}

static void auto_rx(const int16_t *samples, size_t n, rtxStatus_t *status)
{
    static const int kinds[] = { DV_KIND_NXDN, DV_KIND_YSF, DV_KIND_DMR,
                                 DV_KIND_DSTAR };
    uint8_t ran = status->dv.nxdn_ran;
    uint8_t dgid = status->dv.ysf_rx_dgid;
    long long now = getTick();
    int carrier = auto_carrier(status);
    size_t i;

    /* What was heard belongs to one frequency. */
    if (status->rxFrequency != auto_det.freq) {
        auto_last = -1;
        memset(&auto_det, 0, sizeof(auto_det));
        auto_det.freq = status->rxFrequency;
    }

    /* A monitor: any RAN, any DG-ID (and any DMR slot, dmr_on_slot). */
    status->dv.nxdn_ran = 0;
    status->dv.ysf_rx_dgid = 0;

    if (auto_lock >= 0) {
        kind = auto_lock;
        nx_soft = (kind == DV_KIND_NXDN);
        rx_kind(samples, n, status);
        auto_capture(kind, status);
        /* A digital call, and its end: FM waits AUTO_DIG_MS more. */
        auto_dig_tick = now ? now : 1;
        if (auto_busy(status)) {
            auto_quiet_tick = now;
        } else if (now - auto_quiet_tick > AUTO_QUIET_MS) {
#if defined(PLATFORM_C62)
            printf("dv auto: end of %d\n", auto_lock);
#endif
            if (kind == DV_KIND_DMR && dmr_track)
                dmr_call_end("call lost");
            status->dv_synced = 0;
            status->dv_rx[0] = '\0';
            dstar_clear_fields(status);
            /* Back to listening for every mode, from a clean state. */
            dv_link_reset(DV_KIND_AUTO, sym_rate);
            auto_fm_reset();
        }
    } else {
#ifdef AUTO_P25
        if (auto_p25_hint)
            auto_dig_tick = now ? now : 1;
        auto_p25_hint = 0;
#endif
        for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
            int pcm_before = pcm_n;
            int sync;

            kind = kinds[i];
            nx_soft = (kind == DV_KIND_NXDN);
            auto_hint = 0;
            rx_kind(samples, n, status);
            sync = auto_hint || locked || status->dv_synced ||
                   (kind == DV_KIND_DSTAR && ds_in_voice);
            if (sync)
                auto_dig_tick = now ? now : 1;
            /*
             * The mode heard last needs only its sync, on a carrier,
             * unless FM already plays: a false sync in speech must not
             * cut it.
             */
            if (auto_confirmed(status) ||
                (kind == auto_last && sync && carrier && !auto_fm)) {
                auto_lock = kind;
                auto_fm = 0;
                auto_quiet_tick = now;
                auto_capture(kind, status);
#if defined(PLATFORM_C62)
                printf("dv auto: locked on %d\n", kind);
#endif
                break;
            }
            /*
             * Not a call yet: nothing of it may block the others, and
             * what it decoded is not played.
             */
            pcm_n = pcm_before;
            locked = 0;
            status->dv_synced = 0;
            status->dv_rx[0] = '\0';
            dstar_clear_fields(status);
        }
    }

#ifdef CONFIG_YSF
    /* M17 goes to the M17 receiver: note it, to answer it. */
    if (auto_m17)
        auto_capture(AUTO_LAST_M17, status);
#endif
#ifdef AUTO_P25
    /* P25 goes to the P25 receiver: note its NAC, to answer it. */
    if (auto_p25)
        auto_capture(AUTO_LAST_P25, status);
#endif

    if (auto_lock < 0) {
        if (carrier) {
            long long held;
            int play;

            if (auto_sql_tick == 0)
                auto_sql_tick = now ? now : 1;
            held = now - auto_sql_tick;
            /*
             * FM stays silent until it is FM: a carrier held without
             * any digital sync for AUTO_DIG_MS, so the start of a
             * digital call is not heard while it is identified. FM
             * heard last opens at once.
             */
            if (auto_fm)
                play = 1;
            else if (auto_last == AUTO_LAST_FM)
                play = held >= AUTO_FM_FAST_MS;
            else
                play = held >= AUTO_FM_HOLD_MS && held >= AUTO_DIG_MS &&
                       (auto_dig_tick == 0 ||
                        now - auto_dig_tick >= AUTO_DIG_MS);
            if (play) {
                if (!auto_fm) {
                    auto_fm_reset();
                    auto_fm_tick = now;
                }
                auto_fm = 1;
                auto_fm_play(samples, n);
                if (auto_last != AUTO_LAST_FM &&
                    now - auto_fm_tick >= AUTO_FM_SURE_MS)
                    auto_capture(AUTO_LAST_FM, status);
            }
        } else {
            auto_sql_tick = 0;
            auto_fm = 0;
        }
        kind = DV_KIND_AUTO;
        nx_soft = 0;
    }

    status->dv.nxdn_ran = ran;
    status->dv.ysf_rx_dgid = dgid;
}
#endif

void dv_link_rx(const int16_t *samples, size_t n, rtxStatus_t *status)
{
#ifdef CONFIG_DVAUTO
    if (auto_on) {
        if (samples != NULL && status != NULL && n > 0)
            auto_rx(samples, n, status);
        return;
    }
#endif
    rx_kind(samples, n, status);
}

/*
 * Microphone level into the AMBE encoder (NXDN, C4FM). It was divided
 * by 4 because full-scale speech seemed to make frames the far radio
 * rejected; that was the encoder running late (silence superframes),
 * fixed since. At /4 the far radio needed its volume at maximum
 * (8/12/2026). The encoder takes full-scale and clipped speech without
 * error (host test up to 16x full scale), so no division: +12 dB.
 */
#define DV_MIC_DIV 1

static void voice_bits(int mbe_kind, const int16_t *mic, uint8_t *bits,
                       size_t nbytes)
{
    int16_t silence[MBE_PCM];
    int16_t soft[MBE_PCM];
    const int16_t *src = mic;
    unsigned i;

    memset(bits, 0, nbytes);
    if (!mbe_can_encode(mbe_kind))
        return;
    if (src == NULL) {
        memset(silence, 0, sizeof(silence));
        src = silence;
    } else {
        for (i = 0; i < MBE_PCM; i++)
            soft[i] = (int16_t) (src[i] / DV_MIC_DIV);
        src = soft;
    }
    mbe_encode(mbe_kind, src, bits);
}

void dv_link_push_mic(const int16_t *mic)
{
    if (mic == NULL)
        return;
    pthread_mutex_lock(&enc_lock);
    if (kind == DV_KIND_DSTAR) {
        if (dstar_mic_n >= DS_MIC_RING) {
            memmove(dstar_mic[0], dstar_mic[1],
                    (DS_MIC_RING - 1) * sizeof(dstar_mic[0]));
            dstar_mic_n = DS_MIC_RING - 1;
        }
        memcpy(dstar_mic[dstar_mic_n], mic, sizeof(dstar_mic[0]));
        dstar_mic_n++;
        pthread_mutex_unlock(&enc_lock);
        return;
    }
#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF) {
        /* What comes after PTT release is not sent. */
        if (ysf_closing) {
            pthread_mutex_unlock(&enc_lock);
            return;
        }
        if (ysf_mic_n >= YSF_MIC_RING) {
            memmove(ysf_mic[0], ysf_mic[1],
                    (YSF_MIC_RING - 1) * sizeof(ysf_mic[0]));
            ysf_mic_n = YSF_MIC_RING - 1;
        }
        memcpy(ysf_mic[ysf_mic_n], mic, sizeof(ysf_mic[0]));
        ysf_mic_n++;
        pthread_mutex_unlock(&enc_lock);
        return;
    }
#endif
#ifdef DV_P25
    if (kind == DV_KIND_P25) {
        if (p25_mic_n >= 5) {
            memmove(p25_mic[0], p25_mic[1], 4 * sizeof(p25_mic[0]));
            p25_mic_n = 4;
        }
        memcpy(p25_mic[p25_mic_n], mic, sizeof(p25_mic[0]));
        p25_mic_n++;
        pthread_mutex_unlock(&enc_lock);
        return;
    }
#endif
#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR) {
        /* What comes after PTT release is not sent. */
        if (dmr_closing) {
            pthread_mutex_unlock(&enc_lock);
            return;
        }
        if (dmr_mic_n >= DMR_MIC_RING) {
            memmove(dmr_mic[0], dmr_mic[1],
                    (DMR_MIC_RING - 1) * sizeof(dmr_mic[0]));
            dmr_mic_n = DMR_MIC_RING - 1;
        }
        memcpy(dmr_mic[dmr_mic_n], mic, sizeof(dmr_mic[0]));
        dmr_mic_n++;
        pthread_mutex_unlock(&enc_lock);
        return;
    }
#endif
    if (kind == DV_KIND_DPMR) {
        if (dpmr_mic_n >= DPMR_MIC_RING) {
            memmove(dpmr_mic[0], dpmr_mic[1],
                    (DPMR_MIC_RING - 1) * sizeof(dpmr_mic[0]));
            dpmr_mic_n = DPMR_MIC_RING - 1;
        }
        memcpy(dpmr_mic[dpmr_mic_n], mic, sizeof(dpmr_mic[0]));
        dpmr_mic_n++;
        pthread_mutex_unlock(&enc_lock);
        return;
    }
    if (kind != DV_KIND_NXDN) {
        pthread_mutex_unlock(&enc_lock);
        return;
    }
    if (nxdn_mic_n >= NX_MIC_RING) {
        memmove(nxdn_mic[0], nxdn_mic[1],
                (NX_MIC_RING - 1) * sizeof(nxdn_mic[0]));
        nxdn_mic_n = NX_MIC_RING - 1;
    }
    memcpy(nxdn_mic[nxdn_mic_n], mic, sizeof(nxdn_mic[0]));
    nxdn_mic_n++;
    pthread_mutex_unlock(&enc_lock);
}

static size_t nxdn_send_packed(const uint8_t packed[48],
                               int16_t *out, size_t cap)
{
    uint8_t dibits[192];
    size_t w = 0;
    unsigned s;

    nxdn_bits_to_dibits(packed, dibits);
    nxdn_pn_dibits(dibits);
    if (!nx_soft) {
        fsk4_set_unit((800 * 23000) / 2400);
        return fsk4_mod(dibits, 192, sym_rate, out, cap);
    }
    for (s = 0; s < 192 && w + 4 <= cap; s++)
        w += nxdn_mod_dibit(&nx_tx, dibits[s], out + w);
    return w;
}

void dv_link_end(void)
{
    pthread_mutex_lock(&enc_lock);
    if (kind == DV_KIND_NXDN && header_sent)
        nxdn_closing = 1;
    if (kind == DV_KIND_DSTAR && header_sent)
        dstar_closing = 1;
    if (kind == DV_KIND_DPMR && header_sent)
        dpmr_closing = 1;
#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF && header_sent)
        ysf_closing = 1;
#endif
#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR && header_sent)
        dmr_closing = 1;
#endif
#ifdef DV_P25
    if (kind == DV_KIND_P25 && header_sent)
        p25_closing = 1;
#endif
    pthread_mutex_unlock(&enc_lock);
}

void dv_link_stats(unsigned *rx_sf, unsigned *rx_drop,
                   unsigned *tx_sf, unsigned *tx_sil)
{
    pthread_mutex_lock(&enc_lock);
    *rx_sf = st_rx_sf;
    *rx_drop = st_rx_drop;
    *tx_sf = st_tx_sf;
    *tx_sil = st_tx_sil;
    st_rx_sf = 0;
    st_rx_drop = 0;
    st_tx_sf = 0;
    st_tx_sil = 0;
    pthread_mutex_unlock(&enc_lock);
}

int dv_link_finished(void)
{
    if (kind == DV_KIND_DSTAR)
        return !header_sent || dstar_done;
    if (kind == DV_KIND_DPMR)
        return !header_sent || dpmr_done;
#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF)
        return !header_sent || ysf_done >= YSF_TC_FRAMES;
#endif
#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR)
        return !header_sent || dmr_done;
#endif
#ifdef DV_P25
    if (kind == DV_KIND_P25)
        return !header_sent || p25_done;
#endif
    if (kind != DV_KIND_NXDN || !header_sent)
        return 1;
    return nxdn_rel_sent;
}

size_t dv_link_tx_flush(int16_t *out, size_t cap)
{
    if (out == NULL || cap < 64)
        return 0;
#ifdef DV_P25
    if (kind == DV_KIND_P25)
        return ysf_mod_flush(&p25_txm, out);
#endif
#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR)
        return ysf_mod_flush(&dmr_txm, out);
#endif
#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF)
        return ysf_mod_flush(&ysf_txm, out);
#endif
    if (kind == DV_KIND_DPMR)
        return nxdn_mod_flush(&dpmr_txm, out);
    if (kind == DV_KIND_NXDN) {
#ifdef DV_NX96
        if (nx96)
            return ysf_mod_flush(&nx96_txm, out);
#endif
        if (nx_soft)
            return nxdn_mod_flush(&nx_tx, out);
    }
    return 0;
}

#ifdef CONFIG_YSF
static size_t ysf_send(const uint8_t packed[YSF_FRAME_BYTES],
                       int16_t *out, size_t cap)
{
    uint8_t dibits[YSF_FRAME_DIBITS];
    size_t w = 0;
    unsigned s;

    ysf_bytes_to_dibits(packed, YSF_FRAME_BYTES, dibits);
    for (s = 0; s < YSF_FRAME_DIBITS && w + 4 <= cap; s++)
        w += ysf_mod_dibit(&ysf_txm, dibits[s], out + w);
    return w;
}

/*
 * Up to five queued voice blocks into the frame, over the silence it
 * holds. Under enc_lock. Returns how many went in.
 */
static unsigned ysf_apply(uint8_t *packed, uint8_t dt)
{
    uint8_t *payload = packed + YSF_SYNC_BYTES + YSF_FICH_BYTES;
    unsigned b;

    for (b = 0; b < YSF_BLOCKS && ysf_txq_n > 0; b++) {
        const uint8_t *v = ysf_txq[ysf_txq_r];

        if (dt == YSF_DT_VD_MODE2)
            memcpy(payload + 18 * b + 5, v, 13);
        else if (dt == YSF_DT_VD_MODE1)
            memcpy(payload + 18 * b + 9, v, 9);
        else if (dt == YSF_DT_VOICE_FR)
            /*
             * VW: five IMBE blocks fill the payload, no data channel, in
             * every frame (FN 0..6, FT 6 as YSF2P25 sends to Yaesu
             * radios; the shorter first frame of a Yaesu is optional).
             */
            memcpy(payload + 18 * b, v, 18);
        ysf_txq_r = (ysf_txq_r + 1) % YSF_TXQ;
        ysf_txq_n--;
    }
    return b;
}

/*
 * One voice block into the queue. The encode runs outside enc_lock; the
 * transmit side only ever copies finished blocks.
 */
static int ysf_prime_one(rtxStatus_t *status)
{
    uint8_t dt;
    int16_t pcm[MBE_PCM];
    uint8_t block[18];
    unsigned gen;
    int have_mic = 0;

    if (status == NULL)
        return 0;
    pthread_mutex_lock(&enc_lock);
    if (!header_sent || ysf_txq_n >= YSF_TXQ) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    dt = ysf_dt_usable(status->dv.ysf_dt);
    if (dt != YSF_DT_VD_MODE1 && dt != YSF_DT_VD_MODE2 &&
        dt != YSF_DT_VOICE_FR) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    /* Only a real microphone frame, as for NXDN. */
    if (ysf_mic_n == 0) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    memcpy(pcm, ysf_mic[0], sizeof(pcm));
    have_mic = 1;
    ysf_mic_n--;
    if (ysf_mic_n > 0)
        memmove(ysf_mic[0], ysf_mic[1],
                (size_t) ysf_mic_n * sizeof(ysf_mic[0]));
    gen = enc_gen;
    pthread_mutex_unlock(&enc_lock);

    memset(block, 0, sizeof(block));
    if (dt == YSF_DT_VD_MODE2) {
        uint8_t parms[7];
        int16_t soft[MBE_PCM];
        unsigned i;

        for (i = 0; i < MBE_PCM; i++)
            soft[i] = (int16_t) (pcm[i] / DV_MIC_DIV);
        if (mbe_encode_ambe49(soft, parms) == 0)
            ysf_vd2_pack(parms, block);
    } else if (dt == YSF_DT_VOICE_FR) {
        if (mbe_encode_imbe_vw(pcm, block) != 0)
            memcpy(block, ysf_vw_sil, sizeof(ysf_vw_sil));
    } else {
        voice_bits(MBE_PLUS, have_mic ? pcm : NULL, block, 9);
    }

    pthread_mutex_lock(&enc_lock);
    if (gen == enc_gen && ysf_txq_n < YSF_TXQ) {
        memcpy(ysf_txq[(ysf_txq_r + ysf_txq_n) % YSF_TXQ], block,
               sizeof(block));
        ysf_txq_n++;
    }
    pthread_mutex_unlock(&enc_lock);
    return 1;
}
#endif

/*
 * D-STAR AMBE silence and slow data, as bytes sent LSB first (the
 * D-STAR byte order on air). The slow data filler is 0x66 0x66 0x66
 * scrambled with 0x70 0x4f 0x93; the data sync of every 21st frame
 * is not scrambled.
 */
static const uint8_t dstar_null_ambe[9] = {
    0x9e, 0x8d, 0x32, 0x88, 0x26, 0x1a, 0x3f, 0x61, 0xe8
};
static const uint8_t dstar_data_sync[3] = { 0x55, 0x2d, 0x16 };
static const uint8_t dstar_slow_scramble[3] = { 0x70, 0x4f, 0x93 };

/*
 * D-STAR microphone gain, in eighths. It was +6 dB (D-STAR heard weak
 * on the hotspot, 10/12/2026); dv_io now brings every digital mode's
 * microphone to the same level (core/mic_agc.c), so it is 0 dB here.
 * Above DS_MIC_KNEE the peaks are still compressed, not clipped.
 */
#define DS_MIC_GAIN8 8
#define DS_MIC_KNEE  24000

static int16_t dstar_mic_gain(int16_t x)
{
    int32_t v = ((int32_t) x * DS_MIC_GAIN8) / 8;
    int32_t a = v < 0 ? -v : v;

    if (a > DS_MIC_KNEE) {
        const int32_t room = 32767 - DS_MIC_KNEE;
        int32_t over = a - DS_MIC_KNEE;

        a = DS_MIC_KNEE + (int32_t) (((int64_t) over * room) /
                                     (over + room));
    }
    return (int16_t) (v < 0 ? -a : a);
}

/* One voice frame from the encoder thread; 0 when none is waiting. */
static int dstar_prime_one(void)
{
    int16_t pcm[MBE_PCM];
    uint8_t v[9];
    unsigned gen;
    unsigned i;

    /*
     * Once PTT is released nothing more is encoded, as in the other
     * modes: the call still runs to the end of its superframe (up to
     * 400 ms), and the microphone of that time (the PTT click, handling
     * noise) was sent as voice, heard as artefacts at every end. The
     * frames already queued go out, then the D-STAR silence frame.
     */
    pthread_mutex_lock(&enc_lock);
    if (dstar_closing || dstar_mic_n == 0 || dstar_txq_n >= DS_TXQ) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    memcpy(pcm, dstar_mic[0], sizeof(pcm));
    dstar_mic_n--;
    if (dstar_mic_n > 0)
        memmove(dstar_mic[0], dstar_mic[1],
                (size_t) dstar_mic_n * sizeof(dstar_mic[0]));
    gen = enc_gen;
    pthread_mutex_unlock(&enc_lock);

    for (i = 0; i < MBE_PCM; i++)
        pcm[i] = dstar_mic_gain(pcm[i]);
    if (mbe_encode(MBE_DSTAR, pcm, v) != 0)
        return 1;

    pthread_mutex_lock(&enc_lock);
    if (gen == enc_gen && dstar_txq_n < DS_TXQ) {
        memcpy(dstar_txq[(dstar_txq_r + dstar_txq_n) % DS_TXQ], v, 9);
        dstar_txq_n++;
    }
    pthread_mutex_unlock(&enc_lock);
    return 1;
}

/*
 * The header, repeated in the slow data after the message (type 0x5n,
 * n bytes, 5 a block), so a station that missed it still gets the
 * callsigns. It runs on across superframes, 9 blocks a header.
 */
static uint8_t  ds_tx_hdr[41];
static unsigned ds_tx_hdr_pos;

/* Text message sent in the slow data, 20 characters; 0 = none. */
static char ds_tx_msg[20];
static int  ds_tx_msg_on;

static void dstar_set_msg(const char msg[20])
{
    unsigned i;

    ds_tx_msg_on = 0;
    for (i = 0; i < 20; i++) {
        char c = msg[i];

        if (c == '\0') {
            memset(ds_tx_msg + i, ' ', 20 - i);
            break;
        }
        ds_tx_msg[i] = (c >= 0x20 && c < 0x7f) ? c : ' ';
        if (c != ' ')
            ds_tx_msg_on = 1;
    }
}

static void dstar_pack_voice(uint8_t bits[96])
{
    uint8_t v[9];
    uint8_t data[3];
    int have = 0;
    unsigned i;

    pthread_mutex_lock(&enc_lock);
    if (dstar_txq_n > 0) {
        memcpy(v, dstar_txq[dstar_txq_r], 9);
        dstar_txq_r = (dstar_txq_r + 1) % DS_TXQ;
        dstar_txq_n--;
        have = 1;
    }
    pthread_mutex_unlock(&enc_lock);

    st_tx_sf++;
    for (i = 0; i < 72; i++) {
        if (have)
            bits[i] = (uint8_t) ((v[i >> 3] >> (7 - (i & 7))) & 1u);
        else
            bits[i] = (uint8_t) ((dstar_null_ambe[i >> 3] >> (i & 7)) & 1u);
    }
    if (!have)
        st_tx_sil++;

    if ((dstar_n % 21u) == 0) {
        memcpy(data, dstar_data_sync, 3);
    } else {
        /*
         * Frames 1..8 after the sync: the message, four 6-byte blocks
         * (type 0x40 + block, five characters). Then filler.
         */
        unsigned k = (dstar_n % 21u) - 1u;
        uint8_t blk[6];

        memset(blk, 0x66, sizeof(blk));
        if (ds_tx_msg_on && k < 8) {
            blk[0] = (uint8_t) (0x40u + k / 2u);
            memcpy(blk + 1, ds_tx_msg + 5 * (k / 2u), 5);
        } else if (k < 20) {
            unsigned at = ds_tx_hdr_pos;
            unsigned len = sizeof(ds_tx_hdr) - at;

            if (len > 5)
                len = 5;
            blk[0] = (uint8_t) (0x50u + len);
            memcpy(blk + 1, ds_tx_hdr + at, len);
            /* The second frame of a block moves on to the next one. */
            if ((k & 1u) == 1u)
                ds_tx_hdr_pos = (at + len) % sizeof(ds_tx_hdr);
        }
        for (i = 0; i < 3; i++)
            data[i] = (uint8_t) (blk[3 * (k & 1u) + i] ^
                                 dstar_slow_scramble[i]);
    }
    dstar_n++;
    for (i = 0; i < 24; i++)
        bits[72 + i] = (uint8_t) ((data[i >> 3] >> (i & 7)) & 1u);
}

static const uint8_t nxdn_silence[9] = {
    0xb9, 0xe8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2a, 0x6b
};

/* One AMBE+2 frame from the encoder thread; 0 when none is waiting. */
static int dpmr_prime_one(void)
{
    int16_t pcm[MBE_PCM];
    uint8_t frame[9];
    unsigned gen;

    pthread_mutex_lock(&enc_lock);
    if (!dpmr_hdr_done || dpmr_mic_n == 0 || dpmr_txq_n >= DPMR_TXQ) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    memcpy(pcm, dpmr_mic[0], sizeof(pcm));
    dpmr_mic_n--;
    if (dpmr_mic_n > 0)
        memmove(dpmr_mic[0], dpmr_mic[1],
                (size_t) dpmr_mic_n * sizeof(dpmr_mic[0]));
    gen = enc_gen;
    pthread_mutex_unlock(&enc_lock);

    voice_bits(MBE_PLUS, pcm, frame, sizeof(frame));

    pthread_mutex_lock(&enc_lock);
    if (gen == enc_gen && dpmr_txq_n < DPMR_TXQ) {
        memcpy(dpmr_txq[(dpmr_txq_r + dpmr_txq_n) % DPMR_TXQ], frame, 9);
        dpmr_txq_n++;
    }
    pthread_mutex_unlock(&enc_lock);
    return 1;
}

static size_t dpmr_send(const uint8_t *dibits, size_t n, int16_t *out,
                        size_t cap)
{
    size_t w = 0;
    size_t s;

    for (s = 0; s < n && w + 4 <= cap; s++)
        w += nxdn_mod_dibit(&dpmr_txm, dibits[s], out + w);
    return w;
}

/*
 * A dPMR voice call as ETSI TS 102 658 Mode 1 radios send it: one
 * header frame, superframes of four 80 ms payload frames, the last
 * superframe completed with silence, then the end frame. IDs are the
 * dialled 7-digit numbers mapped to the air interface (B2); the channel
 * code comes from the transmit frequency (clause 6.1.5.1).
 */
static size_t dpmr_tx(int16_t *out, size_t cap, rtxStatus_t *status)
{
    uint8_t dibits[DPMR_PREAMBLE / 2 + 156];
    uint32_t called = dpmr_ai_id(status->dv.dpmr_called & 0xffffffu);
    uint32_t own = dpmr_ai_id(status->dv.dpmr_own & 0xffffffu);
    uint8_t cc = dpmr_channel_code(status->txFrequency);

    if (cap < 1024)
        return 0;
    if (!header_sent) {
        size_t n;

        header_sent = 1;
        dpmr_fn = 0;
        n = dpmr_tx_header(called, own, cc, DPMR_PREAMBLE, dibits);
        pthread_mutex_lock(&enc_lock);
        dpmr_hdr_done = 1;
        pthread_mutex_unlock(&enc_lock);
        return dpmr_send(dibits, n, out, cap);
    }
    if (dpmr_closing && dpmr_fn == 0) {
        if (dpmr_done)
            return 0;
        dpmr_tx_end(dibits);
        dpmr_done = 1;
        return dpmr_send(dibits, DPMR_SYMS_END, out, cap);
    }
    {
        uint8_t tch[4][9];
        unsigned v;
        int sil = 0;

        pthread_mutex_lock(&enc_lock);
        st_tx_sf++;
        for (v = 0; v < 4; v++) {
            if (dpmr_txq_n > 0) {
                memcpy(tch[v], dpmr_txq[dpmr_txq_r], 9);
                dpmr_txq_r = (dpmr_txq_r + 1) % DPMR_TXQ;
                dpmr_txq_n--;
            } else {
                memcpy(tch[v], nxdn_silence, 9);
                sil = 1;
            }
        }
        if (sil)
            st_tx_sil++;
        pthread_mutex_unlock(&enc_lock);
        dpmr_tx_payload(dpmr_fn, called, own, cc,
                        (const uint8_t (*)[9]) tch, dibits);
        dpmr_fn = (dpmr_fn + 1u) & 3u;
        return dpmr_send(dibits, DPMR_SYMS_FRAME, out, cap);
    }
}

static int nxdn_assemble(rtxStatus_t *status,
                         const uint8_t slots[4][9],
                         uint8_t packed[48])
{
    nxdn_frame_t frame;
    uint8_t l3[9];
    unsigned i;
    unsigned part;
    uint16_t src;
    uint16_t dst;

    memset(&frame, 0, sizeof(frame));
    frame.rfct = 2;
    frame.fct = 2;
    frame.option = 3;
    frame.direction = 0;
    frame.ran = (uint8_t) (status->dv.nxdn_ran & 0x3f);
    src = status->dv.nxdn_src;
    dst = status->dv.nxdn_dst;
    memset(l3, 0, sizeof(l3));
    l3[0] = 0x01;
    l3[2] = (uint8_t) (1u << 5);
    l3[3] = (uint8_t) (src >> 8);
    l3[4] = (uint8_t) src;
    l3[5] = (uint8_t) (dst >> 8);
    l3[6] = (uint8_t) dst;
    part = (unsigned) (nxdn_part & 3);
    frame.structure = (uint8_t) (3u - part);
    for (i = 0; i < 18; i++) {
        unsigned at = part * 18u + i;

        if (l3[at >> 3] & (uint8_t) (0x80u >> (at & 7)))
            nxdn_store_bit(frame.payload, i, 1);
    }
    memcpy(frame.voice, slots, sizeof(frame.voice));
    nxdn_part++;
    return nxdn_frame_encode(&frame, packed);
}

/*
 * One AMBE slot. Four of them make the next superframe. The encode
 * runs outside enc_lock, so the transmit fill (dv_link_tx) can take
 * the lock at any time without waiting for the vocoder.
 */
static int nxdn_one_slot(rtxStatus_t *status)
{
    int16_t pcm[MBE_PCM];
    uint8_t slot[9];
    unsigned gen;
    int have_mic = 0;

    if (status == NULL || !nx_soft)
        return 0;
    pthread_mutex_lock(&enc_lock);
    /*
     * Start as soon as the last VCALL is queued. Waiting until the
     * DMA drained it left the first voice frame as silence only.
     */
    /*
     * Only a real microphone frame is encoded. Encoding silence when
     * the next frame had not arrived yet put coded silence between
     * the words: the cyclic dip heard on the far radio. When the
     * queue runs short, dv_link_tx sends a silence superframe itself.
     */
    if (nxdn_closing || !nxdn_hdr_done || nxdn_txq_n >= NX_TX_RING ||
        nxdn_mic_n == 0) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    memcpy(pcm, nxdn_mic[0], sizeof(pcm));
    have_mic = 1;
    nxdn_mic_n--;
    if (nxdn_mic_n > 0)
        memmove(nxdn_mic[0], nxdn_mic[1],
                (size_t) nxdn_mic_n * sizeof(nxdn_mic[0]));
    gen = enc_gen;
    pthread_mutex_unlock(&enc_lock);

    if (mbe_can_encode(MBE_PLUS))
        voice_bits(MBE_PLUS, have_mic ? pcm : NULL, slot, 9);
    else
        memcpy(slot, nxdn_silence, 9);

    pthread_mutex_lock(&enc_lock);
    if (gen == enc_gen && nxdn_txq_n < NX_TX_RING) {
        memcpy(nxdn_txq[(nxdn_txq_r + nxdn_txq_n) % NX_TX_RING], slot, 9);
        nxdn_txq_n++;
    }
    pthread_mutex_unlock(&enc_lock);
    return 1;
}

/* Valid superframe with no vocoder, so the carrier does not stop. */
static int nxdn_silence_super(rtxStatus_t *status, uint8_t packed[48])
{
    uint8_t slots[4][9];
    unsigned i;

    for (i = 0; i < 4; i++)
        memcpy(slots[i], nxdn_silence, 9);
    return nxdn_assemble(status, slots, packed);
}

int dv_link_prime(rtxStatus_t *status)
{
    if (status == NULL)
        return 0;
    if (kind == DV_KIND_DSTAR)
        return dstar_prime_one();
    if (kind == DV_KIND_NXDN)
        return nxdn_one_slot(status);
    if (kind == DV_KIND_DPMR)
        return dpmr_prime_one();
#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF)
        return ysf_prime_one(status);
#endif
#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR)
        return dmr_prime_one();
#endif
#ifdef DV_P25
    if (kind == DV_KIND_P25)
        return p25_prime_one();
#endif
    return 0;
}

int dv_link_work(rtxStatus_t *status)
{
    if (status == NULL)
        return 0;
    /*
     * Receive first. A queued slot is one 20 ms voice frame; the
     * side thread drains them while the DMA plays the speaker.
     */
    if (nx_soft && nxdn_pend_n > 0 && pcm_n < 4) {
        take_voice(MBE_PLUS, nxdn_pend[nxdn_pend_r]);
        nxdn_pend_r = (nxdn_pend_r + 1) % NX_RX_RING;
        nxdn_pend_n--;
        return 1;
    }
#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF && ysf_slot_n > 0 && pcm_n < 4) {
        ysf_emit_one();
        return 1;
    }
#endif
    if (kind == DV_KIND_DSTAR && ds_pend_n > 0 && pcm_n < 4) {
        dstar_emit_one();
        return 1;
    }
#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR && dmr_pend_n > 0 && pcm_n < 4) {
        dmr_emit_one();
        return 1;
    }
#endif
    return dv_link_prime(status);
}

void dv_link_after_tx(int drained)
{
    (void) drained;
    /* hdr_done is set when the last header is queued, see dv_link_tx. */
}

#ifdef CONFIG_YSF
/*
 * DN silence: the 49 parameter bits of the AMBE+2 silence frame
 * (nxdn_silence, the DMR one, after FEC and descrambling). It was made
 * by encoding zeros on the first silent frame, from the transmit side
 * while the encoder thread could be running the same encoder.
 */
static const uint8_t ysf_dn_sil_parms[7] = {
    0xf8, 0x01, 0xa9, 0x9f, 0x8c, 0xe0, 0x80
};
static uint8_t ysf_dn_sil[13];
static int     ysf_dn_sil_ok;

static void ysf_ensure_dn_silence(void)
{
    if (ysf_dn_sil_ok)
        return;
    ysf_vd2_pack(ysf_dn_sil_parms, ysf_dn_sil);
    ysf_dn_sil_ok = 1;
}

/* Coded silence, not the PRN filler. A Yaesu drops a frame of noise. */
static void ysf_put_silence(uint8_t *packed, uint8_t dt)
{
    uint8_t *payload = packed + YSF_SYNC_BYTES + YSF_FICH_BYTES;
    unsigned b;

    if (dt == YSF_DT_VD_MODE2) {
        ysf_ensure_dn_silence();
        for (b = 0; b < YSF_BLOCKS; b++) {
            if (ysf_dn_sil_ok) {
                memcpy(payload + 18 * b + 5, ysf_dn_sil, 13);
            } else {
                memset(payload + 18 * b + 5, 0, 13);
                memcpy(payload + 18 * b + 5, nxdn_silence, 9);
            }
        }
    } else if (dt == YSF_DT_VD_MODE1) {
        for (b = 0; b < YSF_BLOCKS; b++)
            memcpy(payload + 18 * b + 9, nxdn_silence, 9);
    } else if (dt == YSF_DT_VOICE_FR) {
        for (b = 0; b < YSF_BLOCKS; b++)
            memcpy(payload + 18 * b, ysf_vw_sil, 18);
    }
}
#endif

#ifdef CONFIG_DMR
/*
 * Per-channel DMR settings ride in the spare NXDN byte: colour code in
 * bits 0..3, private call in bit 4, bit 7 set once the operator chose
 * them. A channel that never did uses colour code 1 (the hotspot
 * default), group call.
 */
static uint8_t dmr_cc_of(const rtxStatus_t *status)
{
    uint8_t f = status->dv.nxdn_96;

    return (f & 0x80u) ? (uint8_t) (f & 15u) : 1u;
}

static void dmr_lc_of(const rtxStatus_t *status, dmr_lc *lc)
{
    uint8_t f = status->dv.nxdn_96;

    memset(lc, 0, sizeof(*lc));
    lc->flco = ((f & 0x80u) && (f & 0x10u)) ? DMR_FLCO_PRIVATE
                                             : DMR_FLCO_GROUP;
    lc->dst = status->dv.dpmr_called & 0xFFFFFFu;
    lc->src = status->dv.dpmr_own & 0xFFFFFFu;
}

/*
 * One AMBE frame from the microphone, outside enc_lock as for C4FM.
 * Three of them fill a voice burst.
 */
static int dmr_prime_one(void)
{
    int16_t pcm[MBE_PCM];
    uint8_t frame[9];
    unsigned gen;

    pthread_mutex_lock(&enc_lock);
    if (!header_sent || dmr_txq_n >= DMR_TXQ || dmr_mic_n == 0) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    memcpy(pcm, dmr_mic[0], sizeof(pcm));
    dmr_mic_n--;
    if (dmr_mic_n > 0)
        memmove(dmr_mic[0], dmr_mic[1],
                (size_t) dmr_mic_n * sizeof(dmr_mic[0]));
    gen = enc_gen;
    pthread_mutex_unlock(&enc_lock);

    voice_bits(MBE_PLUS, pcm, frame, sizeof(frame));

    pthread_mutex_lock(&enc_lock);
    if (gen == enc_gen && dmr_txq_n < DMR_TXQ) {
        memcpy(dmr_txq[(dmr_txq_r + dmr_txq_n) % DMR_TXQ], frame, 9);
        dmr_txq_n++;
    }
    pthread_mutex_unlock(&enc_lock);
    return 1;
}

/*
 * What MMDVM_HS sends in the slot it does not use. Our burst goes in
 * one slot, this in the other, with the carrier on throughout: the
 * C62 cannot key the transmitter every 30 ms.
 */
static const uint8_t dmr_fill[39] = {
    0x63, 0xEA, 0x00, 0x76, 0x6C, 0x76, 0xC4, 0x52, 0xC8, 0x78,
    0x09, 0x2D, 0xB8, 0x79, 0x27, 0x57, 0x9B, 0x31, 0xBC, 0x3E,
    0xEA, 0x45, 0xC3, 0x30, 0x49, 0x17, 0x93, 0xAE, 0x8B, 0x6D,
    0xA4, 0xA5, 0xAD, 0xA2, 0xF1, 0x35, 0xB5, 0x3C, 0x1E
};

/* A repeater's idle burst (ETSI TS 102 361-1, the idle message) */
static void dmr_idle_build(uint8_t cc)
{
    static const uint8_t info[12] = { 0xFF, 0x83, 0xDF, 0x17, 0x32, 0x09,
                                      0x4E, 0xD1, 0xE7, 0xCD, 0x8A, 0x91 };
    uint8_t burst[DMR_BURST_BITS] = { 0 };

    dmr_bptc_put(burst, info);
    dmr_slot_type_put(burst, cc, DMR_DT_IDLE);
    dmr_sync_put(burst, DMR_SYNC_BS_DATA);
    dmr_bits_to_dibits(burst, DMR_BURST_DIBITS, dmr_tx_idle);
}

static size_t dmr_send(const uint8_t *burst, int slot, int16_t *out,
                       size_t cap)
{
    uint8_t d[DMR_FRAME_DIBITS];
    size_t w = 0;
    unsigned i;

    dmr_bits_to_dibits(burst, DMR_BURST_DIBITS, d);
    for (i = 0; i < 156; i++)
        d[DMR_BURST_DIBITS + i] =
            (uint8_t) ((dmr_fill[i >> 2] >> (6 - 2 * (i & 3))) & 3u);
    if (slot == 0) {
        /* TS2 as a repeater with no call there: see dmr_tx() */
        memcpy(d + DMR_BURST_DIBITS + DMR_CACH_DIBITS, dmr_tx_idle,
               sizeof(dmr_tx_idle));
        dmr_cach_put(d + DMR_BURST_DIBITS, 1);
        dmr_cach_put(d + DMR_FRAME_DIBITS - DMR_CACH_DIBITS, 0);
    }
    for (i = 0; i < DMR_FRAME_DIBITS && w + 4 <= cap; i++)
        w += ysf_mod_dibit(&dmr_txm, d[i], out + w);
    return w;
}

/*
 * Through a repeater or a duplex hotspot (the channel's TX and RX
 * frequencies differ), the call starts with BS_Dwn_Act CSBKs (ETSI TS
 * 102 361-2): an idle duplex MMDVM listens for nothing else, and only
 * starts its downlink, then takes calls, once one names a radio. Sent
 * for about 360 ms, while the downlink comes up.
 */
#define DMR_WAKE_BURSTS 6
#define DMR_CSBKO_BSDWNACT 0x38

static uint16_t dmr_crc_ccitt(const uint8_t *data, unsigned len)
{
    uint16_t crc = 0;
    unsigned i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= (uint16_t) data[i] << 8;
        for (b = 0; b < 8; b++)
            crc = (crc & 0x8000u) ? (uint16_t) ((crc << 1) ^ 0x1021u)
                                  : (uint16_t) (crc << 1);
    }
    return (uint16_t) ~crc;
}

void dv_link_dmr_plan(int wake, int wake_only, int aligned, long long sync_ms,
                      int offset_ms, int gate)
{
    dmr_plan_gate = gate;
    dmr_plan_wake = wake;
    dmr_plan_wake_only = wake_only;
    dmr_plan_aligned = aligned;
    dmr_plan_sync_ms = sync_ms;
    dmr_plan_offset_ms = offset_ms;
}

/*
 * Filler dibits so that the first burst's sync goes on air when the
 * repeater's downlink sends the wanted slot's (sync_ms, mod 60 ms):
 * an MMDVM in duplex puts an inbound burst on the slot it transmits at
 * that moment. offset_ms is the time from the first sample out of
 * here to the air, plus the receive delay the downlink time carries
 * (Settings > Digital > DMR > Rpt timing). The sync's last symbol is
 * dibit 77 of the burst.
 */
static int dmr_lead_dibits(void)
{
    long long t = dmr_plan_sync_ms - getTick() - dmr_plan_offset_ms -
                  (77 * 1000 + 2400) / 4800;
    long long m = t % 60;

    if (m < 0)
        m += 60;
    return (int) (m * 4800 / 1000);
}

int dv_link_dmr_gate(uint32_t *first, uint32_t *period, uint32_t *len)
{
    if (kind != DV_KIND_DMR || !header_sent || !dmr_txgate || dmr_done)
        return 0;
    /*
     * 8 kHz: a 288-symbol frame is 480 samples, a 132-symbol burst 220,
     * keyed from 1.25 ms before to 1.25 ms after (the 30 ms slot).
     */
    if (first != NULL)
        *first = dmr_burst0 - 10u;
    if (period != NULL)
        *period = 480u;
    if (len != NULL)
        *len = 240u;
    return 1;
}

/* The CSBK's 12 bytes: opcode, FID 0, BS address 0, source, CRC ^ A5A5 */
static void dmr_wake_info(uint32_t src, uint8_t info[12])
{
    uint16_t crc;

    memset(info, 0, 12);
    info[0] = 0x80u | DMR_CSBKO_BSDWNACT; /* last block */
    info[7] = (uint8_t) (src >> 16);
    info[8] = (uint8_t) (src >> 8);
    info[9] = (uint8_t) src;
    crc = (uint16_t) (dmr_crc_ccitt(info, 10) ^ 0xA5A5u);
    info[10] = (uint8_t) (crc >> 8);
    info[11] = (uint8_t) crc;
}

/*
 * A call as a radio in direct mode sends it. On TS2 (the default), the
 * mobile syncs: MMDVM hotspots take them, other radios show them as TS2,
 * and digiham (OpenWebRX) knows no direct-mode sync at all. On TS1, the
 * direct-mode TS1 syncs, the only ones that say TS1, but for one voice
 * sync in four, a repeater's, with slot numbers before the bursts and
 * idle bursts on TS2: digiham needs one voice sync it knows to open, then
 * follows the EMB as long as TS2 has a sync too. Receivers ride over a
 * missed sync, and simplex hotspots, which leave TS1 alone, do not take
 * the repeater's either.
 * Three voice LC headers, voice superframes (sync in burst A, EMB and the
 * embedded LC in B to E, null in F), and two terminators; on TS1 one more
 * header and terminator, first, with the repeater's sync.
 */
static size_t dmr_tx(int16_t *out, size_t cap, rtxStatus_t *status)
{
    uint8_t burst[DMR_BURST_BITS];
    uint8_t info[12];
    dmr_lc lc;
    uint8_t cc = dmr_cc_of(status);
    int slot = dmr_ts_wanted(status);
    int ending;

    if (cap < 512)
        return 0;
    dmr_lc_of(status, &lc);
    memset(burst, 0, sizeof(burst));
    if (!header_sent) {
        header_sent = 1;
        dmr_hdr_left = (slot == 0) ? 4 : 3;
        dmr_term_left = (slot == 0) ? 3 : 2;
        dmr_tx_n = 0;
        dmr_tx_sf = 0;
        dmr_rpt = status->txFrequency != status->rxFrequency;
        dmr_wake_left = (dmr_rpt && dmr_plan_wake) ? DMR_WAKE_BURSTS : 0;
        dmr_lead_left = 0;
        dmr_wake_call = 0;
        dmr_txgate = 0;
        dmr_burst0 = 0;
        if (dmr_rpt) {
            /* The mobile syncs on either slot: its timing tells which */
            slot = 1;
            dmr_hdr_left = 3;
            dmr_term_left = 2;
            if (dmr_plan_wake_only) {
                /* Wake only, then listen for the downlink's timing */
                dmr_hdr_left = 0;
                dmr_term_left = 0;
                dmr_wake_call = 1;
            }
            if (dmr_plan_aligned) {
                dmr_lead_left = dmr_lead_dibits();
                /* 5/3 samples a symbol: sample n is centred on 0.6 n */
                dmr_burst0 = (uint32_t) dmr_lead_left * 5u / 3u;
                dmr_txgate = dmr_plan_gate;
                /* The delay to the air, 1 ms = 8 samples */
                if (dmr_txgate > 0)
                    dmr_burst0 += (uint32_t) (dmr_txgate - 1) * 8u;
            }
        }
        /* One call per plan: the next one asks again */
        dmr_plan_wake = 1;
        dmr_plan_wake_only = 0;
        dmr_plan_aligned = 0;
        dmr_plan_gate = 0;
        dmr_idle_build(cc);
        dmr_emb_lc_build(&lc, dmr_frag);
    }
    if (dmr_rpt)
        slot = 1;
    if (dmr_lead_left > 0) {
        /* Before the first burst: no sync, the carrier on */
        size_t w = 0;
        unsigned i = 0;

        while (dmr_lead_left > 0 && w + 4 <= cap) {
            uint8_t d = (uint8_t) ((dmr_fill[(i >> 2) % sizeof(dmr_fill)] >>
                                    (6 - 2 * (i & 3))) & 3u);

            w += ysf_mod_dibit(&dmr_txm, d, out + w);
            dmr_lead_left--;
            i++;
        }
        return w;
    }
    if (dmr_wake_left > 0) {
        dmr_wake_left--;
        dmr_wake_info(lc.src, info);
        dmr_bptc_put(burst, info);
        dmr_slot_type_put(burst, cc, DMR_DT_CSBK);
        dmr_sync_put(burst, DMR_SYNC_MS_DATA);
        return dmr_send(burst, slot, out, cap);
    }
    if (dmr_wake_call) {
        dmr_done = 1;
        return 0;
    }
    /* The voice coded before PTT release goes out before the terminators */
    pthread_mutex_lock(&enc_lock);
    ending = dmr_closing && dmr_tx_n == 0 && dmr_txq_n == 0;
    pthread_mutex_unlock(&enc_lock);
    if (dmr_hdr_left > 0 || ending) {
        int term = dmr_hdr_left == 0;

        if (term) {
            if (dmr_term_left <= 0) {
                dmr_done = 1;
                return 0;
            }
            dmr_term_left--;
        } else {
            dmr_hdr_left--;
        }
        dmr_full_lc_put(&lc, term ? DMR_MASK_TERMINATOR
                                  : DMR_MASK_LC_HEADER, info);
        dmr_bptc_put(burst, info);
        dmr_slot_type_put(burst, cc, term ? DMR_DT_TERMINATOR
                                          : DMR_DT_LC_HEADER);
        int sync = DMR_SYNC_MS_DATA;

        /* On TS1 one more of each, first, with the repeater's sync */
        if (slot == 0)
            sync = (term ? dmr_term_left == 2 : dmr_hdr_left == 3)
                       ? DMR_SYNC_BS_DATA
                       : DMR_SYNC_TS1_DATA;
        dmr_sync_put(burst, sync);
        return dmr_send(burst, slot, out, cap);
    }
    /*
     * Voice. A superframe is finished before the terminator, so the
     * hotspot never sees a burst A that does not come.
     */
    {
        uint8_t ambe[3][9];
        unsigned f;

        pthread_mutex_lock(&enc_lock);
        st_tx_sf++;
        if (dmr_txq_n < 3 && !dmr_closing)
            st_tx_sil++;
        for (f = 0; f < 3; f++) {
            if (dmr_txq_n == 0) {
                memcpy(ambe[f], nxdn_silence, 9);
                continue;
            }
            memcpy(ambe[f], dmr_txq[dmr_txq_r], 9);
            dmr_txq_r = (dmr_txq_r + 1) % DMR_TXQ;
            dmr_txq_n--;
        }
        pthread_mutex_unlock(&enc_lock);
        dmr_voice_put(burst, ambe);
    }
    if (dmr_tx_n == 0) {
        int sync = DMR_SYNC_MS_VOICE;

        if (slot == 0)
            sync = (dmr_tx_sf % 4 == 0) ? DMR_SYNC_BS_VOICE
                                        : DMR_SYNC_TS1_VOICE;
        dmr_sync_put(burst, sync);
        dmr_tx_sf++;
    } else if (dmr_tx_n <= 4) {
        static const uint8_t lcss[4] = { 1, 3, 3, 2 };

        dmr_emb_put(burst, cc, 0, lcss[dmr_tx_n - 1]);
        dmr_emb_frag_put(burst, dmr_frag[dmr_tx_n - 1]);
    } else {
        dmr_emb_put(burst, cc, 0, 0);
        dmr_emb_frag_put(burst, NULL);
    }
    dmr_tx_n = (dmr_tx_n + 1) % 6;
    return dmr_send(burst, slot, out, cap);
}
#endif

#ifdef DV_NX96
static size_t nx96_send(const uint8_t packed[48], int16_t *out, size_t cap)
{
    uint8_t dibits[192];
    size_t w = 0;
    unsigned i;

    nxdn_bits_to_dibits(packed, dibits);
    nxdn_pn_dibits(dibits);
    for (i = 0; i < 192 && w + 4 <= cap; i++)
        w += ysf_mod_dibit(&nx96_txm, dibits[i], out + w);
    return w;
}

/*
 * NXDN 12.5 kHz transmit, one frame per call: preamble, two VCALL
 * frames, then a voice frame and a VCALL frame in turn (EHR fills one
 * 40 ms frame in two), and TX_REL at the end. The queue and the
 * encoder are the 6.25 kHz ones.
 */
static size_t nx96_tx(int16_t *out, size_t cap, rtxStatus_t *status)
{
    uint8_t ran = (uint8_t) (status->dv.nxdn_ran & 0x3f);
    uint16_t src = status->dv.nxdn_src;
    uint16_t dst = status->dv.nxdn_dst;
    uint8_t packed[48];

    if (!header_sent) {
        static const uint8_t pre[3] = { 0x57, 0x75, 0xfd };
        size_t w = 0;
        unsigned i;

        header_sent = 1;
        nxdn_hdr_left = 2;
        /* 72 alternating symbols, then the frame sync. */
        for (i = 0; i < 84 && w + 4 <= cap; i++) {
            uint8_t dib;

            if (i >= 72) {
                unsigned k = i - 72;

                dib = (uint8_t) ((pre[k / 4] >> (6 - 2 * (k % 4))) & 3);
            } else {
                dib = (i & 1) ? 3 : 1;
            }
            w += ysf_mod_dibit(&nx96_txm, dib, out + w);
        }
        return w;
    }
    if (nxdn_hdr_left > 0) {
        if (nxdn_header_encode(ran, src, dst, 0, packed) != 0)
            return 0;
        nxdn_hdr_left--;
        if (nxdn_hdr_left == 0) {
            pthread_mutex_lock(&enc_lock);
            nxdn_hdr_done = 1;
            pthread_mutex_unlock(&enc_lock);
        }
        return nx96_send(packed, out, cap);
    }
    if (nxdn_closing) {
        if (nxdn_rel_sent)
            return 0;
        if (nxdn_header_encode(ran, src, dst, 1, packed) != 0)
            return 0;
        nxdn_rel_sent = 1;
        return nx96_send(packed, out, cap);
    }
    nx96_phase ^= 1;
    if (!nx96_phase) {
        if (nxdn_header_encode(ran, src, dst, 0, packed) != 0)
            return 0;
        return nx96_send(packed, out, cap);
    }
    {
        uint8_t slots[4][9];
        int ok = 1;
        unsigned k;

        pthread_mutex_lock(&enc_lock);
        st_tx_sf++;
        if (nxdn_txq_n >= 4) {
            for (k = 0; k < 4; k++) {
                memcpy(slots[k], nxdn_txq[nxdn_txq_r], 9);
                nxdn_txq_r = (nxdn_txq_r + 1) % NX_TX_RING;
                nxdn_txq_n--;
            }
            if (nxdn_assemble(status, slots, packed) != 0)
                ok = 0;
        } else {
            st_tx_sil++;
            if (nxdn_silence_super(status, packed) != 0)
                ok = 0;
        }
        pthread_mutex_unlock(&enc_lock);
        if (!ok)
            return 0;
        return nx96_send(packed, out, cap);
    }
}
#endif

#ifdef DV_P25
/*
 * P25 Phase 1 transmit, as a subscriber unit in direct mode or into a
 * repeater: an HDU, then LDU1 and LDU2 in turn (nine IMBE frames each,
 * 180 ms), and at the end a TDULC and a TDU. C4FM at 4800 symbols/s,
 * the outer symbol at 1800 Hz: the C4FM modem with a smaller gain, the
 * same dibit map and P25's own pulse. The channel gives the NAC (0 for $293) in the NXDN
 * source and the talkgroup in the dPMR called ID; the source is the
 * radio ID.
 */
static int p25_build(rtxStatus_t *status)
{
    uint16_t nac = status->dv.nxdn_src ? (uint16_t) (status->dv.nxdn_src
                                                     & 0xFFFu)
                                       : P25_TX_NAC;
    uint16_t tg = (uint16_t) status->dv.dpmr_called;
    uint32_t src = status->dv.dpmr_own & 0xFFFFFFu;
    uint8_t lc[9];

    if (p25_done)
        return 0;
    p25Tx_lcGroup(tg, src, 0, lc);
    if (!header_sent) {
        header_sent = 1;
        p25_next = 1;
        p25_sym_n = p25Tx_hdu(nac, tg, 0, NULL, p25_sym);
    } else if (p25_term > 0) {
        /* TDULC, then TDU */
        p25_sym_n = (p25_term == 2) ? p25Tx_tdulc(nac, lc, p25_sym)
                                    : p25Tx_tdu(nac, p25_sym);
        p25_term--;
        if (p25_term == 0)
            p25_last = 1;
    } else if (p25_last) {
        p25_done = 1;
        return 0;
    } else {
        int closing;

        /*
         * Each LDU1 and LDU2 pair is finished before the end, and the
         * voice coded before PTT release goes out first, the last LDU
         * filled up with silence: up to 340 ms of speech was dropped.
         */
        pthread_mutex_lock(&enc_lock);
        if (p25_closing && !p25_voice_ready && p25_hold_n > 0) {
            for (unsigned f = (unsigned) p25_hold_n; f < P25_LDU_VOICE; f++)
                memcpy(p25_hold[f], p25_silence, P25_IMBE_BITS);
            memcpy(p25_ready, p25_hold, sizeof(p25_ready));
            p25_voice_ready = 1;
            p25_hold_n = 0;
        }
        closing = p25_closing && p25_next == 1 && !p25_voice_ready;
        st_tx_sf++;
        if (!closing && p25_voice_ready) {
            memcpy(p25_ldu, p25_ready, sizeof(p25_ldu));
            p25_voice_ready = 0;
            if (p25_hold_n >= P25_LDU_VOICE) {
                memcpy(p25_ready, p25_hold, sizeof(p25_ready));
                p25_voice_ready = 1;
                p25_hold_n = 0;
            }
        } else if (!closing) {
            for (unsigned f = 0; f < P25_LDU_VOICE; f++)
                memcpy(p25_ldu[f], p25_silence, P25_IMBE_BITS);
            st_tx_sil++;
        }
        pthread_mutex_unlock(&enc_lock);
        if (closing) {
            p25_term = 2;
            return p25_build(status);
        }
        if (p25_next == 1) {
            p25_sym_n = p25Tx_ldu1(nac, lc,
                                   (const uint8_t (*)[P25_IMBE_BITS]) p25_ldu,
                                   p25_sym);
            p25_next = 2;
        } else {
            p25_sym_n = p25Tx_ldu2(nac, NULL,
                                   (const uint8_t (*)[P25_IMBE_BITS]) p25_ldu,
                                   p25_sym);
            p25_next = 1;
        }
    }
    p25_sym_i = 0;
    return 1;
}

/*
 * One frame a call, as for DMR: an LDU takes its voice when it is
 * built, so frames built ahead would go out with silence.
 */
static size_t p25_tx(int16_t *out, size_t cap, rtxStatus_t *status)
{
    size_t w = 0;

    /* An LDU is 864 symbols, 1440 samples at 8 kHz */
    if (cap < 1500 || !p25_build(status))
        return 0;
    while (p25_sym_i < p25_sym_n && w + 4 <= cap)
        w += ysf_mod_dibit(&p25_txm, p25_sym[p25_sym_i++], out + w);
    return w;
}

/*
 * One IMBE frame from the microphone, outside enc_lock: nine fill the
 * next LDU, the following nine wait behind them.
 */
static int p25_prime_one(void)
{
    int16_t pcm[MBE_PCM];
    uint8_t bits[P25_IMBE_BITS];
    unsigned gen;

    pthread_mutex_lock(&enc_lock);
    if (p25_closing || p25_mic_n == 0 || p25_hold_n >= P25_LDU_VOICE) {
        pthread_mutex_unlock(&enc_lock);
        return 0;
    }
    memcpy(pcm, p25_mic[0], sizeof(pcm));
    p25_mic_n--;
    if (p25_mic_n > 0)
        memmove(p25_mic[0], p25_mic[1],
                (size_t) p25_mic_n * sizeof(p25_mic[0]));
    gen = enc_gen;
    pthread_mutex_unlock(&enc_lock);

    if (mbe_encode_imbe_p25(pcm, bits) != 0)
        memcpy(bits, p25_silence, sizeof(bits));

    pthread_mutex_lock(&enc_lock);
    if (gen == enc_gen && p25_hold_n < P25_LDU_VOICE) {
        memcpy(p25_hold[p25_hold_n], bits, sizeof(bits));
        p25_hold_n++;
        if (p25_hold_n >= P25_LDU_VOICE && !p25_voice_ready) {
            memcpy(p25_ready, p25_hold, sizeof(p25_ready));
            p25_voice_ready = 1;
            p25_hold_n = 0;
        }
    }
    pthread_mutex_unlock(&enc_lock);
    return 1;
}
#endif

size_t dv_link_tx(const int16_t *mic, int16_t *out, size_t cap,
                  rtxStatus_t *status)
{
    if (out == NULL || status == NULL)
        return 0;

#ifdef DV_NX96
    if (kind == DV_KIND_NXDN && nx96)
        return nx96_tx(out, cap, status);
#endif

#ifdef CONFIG_DMR
    if (kind == DV_KIND_DMR)
        return dmr_tx(out, cap, status);
#endif
#ifdef DV_P25
    if (kind == DV_KIND_P25)
        return p25_tx(out, cap, status);
#endif
    if (kind == DV_KIND_DSTAR) {
        if (!header_sent) {
            dstar_header_t hdr;
            size_t n = 0;
            unsigned i;

            memset(&hdr, ' ', sizeof(hdr));
            memcpy(hdr.my, status->dv.dstar_my, 8);
            memcpy(hdr.ur, status->dv.dstar_ur, 8);
            memcpy(hdr.rpt1, status->dv.dstar_rpt1, 8);
            memcpy(hdr.rpt2, status->dv.dstar_rpt2, 8);
            memcpy(hdr.sfx, status->dv.dstar_sfx, 4);
            /*
             * Through a repeater or hotspot (RPT1 set, not DIRECT)
             * the header must carry the repeater flag: MMDVMHost
             * drops a header without it ("non repeater RF header").
             */
            dstar_fix_module(hdr.rpt1);
            dstar_fix_module(hdr.rpt2);
            hdr.flags[0] = (hdr.rpt1[0] > ' ' &&
                            memcmp(hdr.rpt1, "DIRECT", 6) != 0)
                               ? 0x40u
                               : 0u;
            hdr.flags[1] = 0;
            hdr.flags[2] = 0;
            dstar_set_msg(status->dv.dstar_msg);
            dstar_header_pack(&hdr, ds_tx_hdr);
            ds_tx_hdr_pos = 0;
            gmsk_tx_reset();
            dstar_ready = 0;
            dstar_n = 0;
            for (i = 0; i < DSTAR_PRE_BITS; i++)
                dstar_tx_bits[n++] = (uint8_t) (1 - (i & 1));
            memcpy(dstar_tx_bits + n, dstar_fs, DSTAR_FS_BITS);
            n += DSTAR_FS_BITS;
            dstar_header_encode(&hdr, dstar_tx_bits + n);
            n += DSTAR_HDR_BITS;
            dstar_tx_n = n;
            dstar_tx_i = 0;
            header_sent = 1;
        }
        /*
         * TX is 48 kHz GMSK (10 samples/bit), same family as M17.
         * The 8 kHz path froze the radio after the header. Chunks
         * of 48 bits are one 10 ms DMA half.
         */
        if (dstar_tx_n > 0 && dstar_tx_i < dstar_tx_n) {
            size_t chunk = dstar_tx_n - dstar_tx_i;
            size_t w;

            if (chunk > 48)
                chunk = 48;
            w = ds_gmsk_tx(dstar_tx_bits + dstar_tx_i, chunk, out, cap);
            dstar_tx_i += chunk;
            if (dstar_tx_i >= dstar_tx_n)
                dstar_tx_n = 0;
            return w;
        }
        if (dstar_ready) {
            size_t left = 96u - (size_t) dstar_tx_i;
            size_t chunk = left > 48 ? 48 : left;
            size_t w;

            w = ds_gmsk_tx(dstar_primed + dstar_tx_i, chunk, out, cap);
            dstar_tx_i += chunk;
            if (dstar_tx_i >= 96) {
                dstar_ready = 0;
                dstar_tx_i = 0;
            }
            return w;
        }
        /*
         * PTT released: the superframe is finished first (voice still
         * queued, then coded silence), so the end pattern follows its
         * 20th frame. A receiver that takes 21 frames after each data
         * sync without looking for the end (dsd-fme) read the end
         * pattern and the silence after it as slow data and voice:
         * garbled text ("C62  lpO O pO...") and noise at every end.
         */
        if (dstar_closing && (dstar_n % 21u) == 0) {
            /*
             * End of transmission: 32 bits of 1010 and the 15-bit end
             * sync (bytes 55 55 55 55 c8 7a sent LSB first), so the
             * far end closes at once instead of timing out.
             *
             * The GMSK filter still holds the last two bits of the end
             * sync once they are pushed: 16 more bits of 1010 bring
             * them out. Without them the far end missed the end sync
             * and played half a second of noise (until its next frame
             * sync was due) after PTT was released.
             *
             * Three times, as MMDVM's modem sends it: digiham
             * (OpenWebRX) looks for the end only where the slow data of
             * a frame would be, 72 bits into the slot after the last
             * frame. A single end pattern lies before that place, so it
             * went on playing noise as voice for up to four superframes
             * after every over. With three, the second one's last half
             * is there. MMDVM and dsd-fme find the first one.
             */
            static const uint8_t eot[6] = {
                0x55, 0x55, 0x55, 0x55, 0xc8, 0x7a
            };
            uint8_t b[3 * 48 + DSTAR_EOT_FLUSH_BITS];
            unsigned i;

            if (dstar_done)
                return 0;
            for (i = 0; i < 3 * 48; i++)
                b[i] = (uint8_t) ((eot[(i % 48) >> 3] >> (i & 7)) & 1u);
            for (i = 3 * 48; i < sizeof(b); i++)
                b[i] = (uint8_t) (1u - (i & 1u));
            dstar_done = 1;
            return ds_gmsk_tx(b, sizeof(b), out, cap);
        }
        {
            (void) mic;
            dstar_pack_voice(dstar_primed);
            dstar_ready = 1;
            dstar_tx_i = 48;
            return ds_gmsk_tx(dstar_primed, 48, out, cap);
        }
    }

    if (kind == DV_KIND_NXDN) {
        uint16_t src;
        uint16_t dst;

        /*
         * Direct-mode voice: RDCH, superframe SACCH, no stealing.
         * That LICH is 0xAC, the same as a radio-to-radio call.
         */
        if (nx_soft && !header_sent) {
            size_t w = 0;
            unsigned s;

            header_sent = 1;
            /* Same count as when the reference first showed the RAN. */
            nxdn_hdr_left = 2;
            for (s = 0; s < 48 && w + 4 <= cap; s++) {
                uint8_t dib;

                if (s >= 36) {
                    static const uint8_t pre[3] = { 0x57, 0x75, 0xfd };
                    unsigned k = s - 36;

                    dib = (uint8_t) ((pre[k / 4] >>
                                      (6 - 2 * (k % 4))) & 3);
                } else if (((48u - 12u - 1u - s) % 2u) != 0) {
                    dib = 1;
                } else {
                    dib = 3;
                }
                w += nxdn_mod_dibit(&nx_tx, dib, out + w);
            }
            return w;
        }

        src = status->dv.nxdn_src;
        dst = status->dv.nxdn_dst;
        if (nxdn_hdr_left > 0) {
            uint8_t ann[48];

            if (nxdn_header_encode((uint8_t) (status->dv.nxdn_ran & 0x3f),
                                   src, dst, 0, ann) != 0)
                return 0;
            nxdn_hdr_left--;
            if (nxdn_hdr_left == 0) {
                pthread_mutex_lock(&enc_lock);
                nxdn_hdr_done = 1;
                pthread_mutex_unlock(&enc_lock);
            }
            return nxdn_send_packed(ann, out, cap);
        }
        if (nxdn_closing) {
            uint8_t ann[48];

            if (nxdn_rel_sent)
                return 0;
            if (nxdn_header_encode((uint8_t) (status->dv.nxdn_ran & 0x3f),
                                   src, dst, 1, ann) != 0)
                return 0;
            nxdn_rel_sent = 1;
            return nxdn_send_packed(ann, out, cap);
        }

        /*
         * Four slots the encoder already made. Otherwise send
         * silence at once, keeping what is queued for the next one:
         * encoding here is what made the reference drop the RAN.
         */
        {
            uint8_t super[48];
            uint8_t slots[4][9];
            int ok = 1;
            unsigned k;

            pthread_mutex_lock(&enc_lock);
            st_tx_sf++;
            if (nxdn_txq_n >= 4) {
                for (k = 0; k < 4; k++) {
                    memcpy(slots[k], nxdn_txq[nxdn_txq_r], 9);
                    nxdn_txq_r = (nxdn_txq_r + 1) % NX_TX_RING;
                    nxdn_txq_n--;
                }
                if (nxdn_assemble(status, slots, super) != 0)
                    ok = 0;
            } else {
                st_tx_sil++;
                if (nxdn_silence_super(status, super) != 0)
                    ok = 0;
            }
            pthread_mutex_unlock(&enc_lock);
            if (!ok)
                return 0;
            return nxdn_send_packed(super, out, cap);
        }
    }

#ifdef CONFIG_YSF
    if (kind == DV_KIND_YSF) {
        ysf_fich fich;
        uint8_t dch[20];
        uint8_t csd2[20];
        uint8_t packed[YSF_FRAME_BYTES];
        int narrow = status->dv.ysf_narrow ? 1 : 0;

        if (narrow != ysf_narrow_applied) {
            int32_t g = YSF_TX_GAIN;

            if (narrow)
                g /= 2;
            /*
             * The gain only: ysf_mod_init cleared the pulse and the
             * 40 Hz pre-compensation set by dv_link_reset, so every
             * call went out without them (eye half shut at the
             * receiver, FICH and DCH CRC errors).
             */
            ysf_txm.gain_q8 = g;
            ysf_narrow_applied = narrow;
        }
        memset(&fich, 0, sizeof(fich));
        memset(dch, ' ', sizeof(dch));
        memset(csd2, ' ', sizeof(csd2));
        memcpy(dch, status->dv.ysf_dest, 10);
        memcpy(dch + 10, status->dv.ysf_src, 10);
        fich.cm = YSF_CM_GROUP;
        fich.dt = ysf_dt_usable(status->dv.ysf_dt);
        fich.dev = narrow ? 1 : 0;
        fich.sc = (uint8_t) (status->dv.ysf_tx_dgid & 0x7f);
        /*
         * As DMR2YSF (MMDVM_CM) sends to Yaesu radios: CS 2, frame
         * total 6, and communication frames numbered 0..6. With FT 0
         * every frame number past 0 was out of range.
         */
        fich.cs = 2;
        fich.ft = 6;
        fich.bn = 0;
        fich.bt = 0;
        /*
         * After the voice, one frame of silence before the terminators:
         * a terminator plays nothing, so the receiver's voice stopped
         * dead in the middle of a sound, heard as a click at each end.
         * The other modes run on in silence to the end of their
         * superframe.
         */
        if (ysf_closing && (ysf_quieted || !ysf_hdr_done)) {
            if (ysf_done >= YSF_TC_FRAMES)
                return 0;
            fich.fi = YSF_FI_TERMINATOR;
            ysf_frame_build(&fich, dch, csd2, packed);
            ysf_done++;
            return ysf_send(packed, out, cap);
        }
        if (!header_sent) {
            header_sent = 1;
            /*
             * Two headers. The PA is still rising on the first, and
             * YSF has no preamble of its own.
             */
            ysf_hdr_left = 2;
        }
        if (ysf_hdr_left > 0) {
            fich.fi = YSF_FI_HEADER;
            fich.fn = 0;
            ysf_frame_build(&fich, dch, csd2, packed);
            ysf_hdr_left--;
            if (ysf_hdr_left == 0) {
                pthread_mutex_lock(&enc_lock);
                ysf_hdr_done = 1;
                pthread_mutex_unlock(&enc_lock);
            }
            return ysf_send(packed, out, cap);
        }
        fich.fi = YSF_FI_COMMUNICATION;
        fich.fn = (uint8_t) (ysf_fn % 7u);
        if (fich.dt == YSF_DT_VD_MODE2) {
            uint8_t unit[10];
            unsigned fn = (unsigned) (ysf_fn % 7u);

            /* DN DCH rotation: Dest, Src, then spaces (MMDVM). */
            memset(unit, ' ', sizeof(unit));
            if (fn == 0)
                memcpy(unit, status->dv.ysf_dest, 10);
            else if (fn == 1)
                memcpy(unit, status->dv.ysf_src, 10);
            memcpy(dch, unit, 10);
        } else if (ysf_fn != 0) {
            /* V/D-1: Dest + Src at FN 0 only (CSD1); CSD2 and CSD3
             * after it carry repeater fields, blank here. */
            memset(dch, ' ', sizeof(dch));
        }
        ysf_fn = (uint8_t) ((ysf_fn + 1u) % 7u);
        ysf_frame_build(&fich, dch, NULL, packed);
        /*
         * The voice queued, over coded silence: a frame with fewer than
         * five blocks ends in silence so the other radio stays in the
         * call, and the queue gains the blocks left out. After PTT
         * release the voice already recorded goes out first, then one
         * frame of silence.
         */
        ysf_put_silence(packed, fich.dt);
        pthread_mutex_lock(&enc_lock);
        /* Console stats: one C4FM frame counts as a superframe. */
        st_tx_sf++;
        {
            unsigned n = ysf_apply(packed, fich.dt);

            if (ysf_closing) {
                if (n == 0)
                    ysf_quieted = 1;
            } else if (n < YSF_BLOCKS) {
                st_tx_sil++;
            }
        }
        pthread_mutex_unlock(&enc_lock);
        return ysf_send(packed, out, cap);
    }
#endif

    if (kind == DV_KIND_DPMR) {
        (void) mic;
        return dpmr_tx(out, cap, status);
    }
    return 0;
}

int dv_link_synced(void)
{
    return locked || auto_fm;
}

int dv_link_wanted(void)
{
    return (locked && !ysf_rej) || auto_fm;
}

int dv_link_auto_heard(void)
{
    if (!auto_on)
        return DV_HEARD_NONE;
#if defined(CONFIG_DVAUTO) && defined(CONFIG_YSF)
    if (auto_m17)
        return DV_HEARD_M17;
#endif
#ifdef AUTO_P25
    if (auto_p25)
        return DV_HEARD_P25;
#endif
    switch (auto_lock) {
    case DV_KIND_DSTAR:
        return DV_HEARD_DSTAR;
    case DV_KIND_NXDN:
        return DV_HEARD_NXDN;
    case DV_KIND_YSF:
        return DV_HEARD_YSF;
    case DV_KIND_DMR:
        return DV_HEARD_DMR;
    default:
        break;
    }
    return auto_fm ? DV_HEARD_FM : DV_HEARD_NONE;
}

int dv_link_auto_detected(dvAutoDet_t *det)
{
#ifdef CONFIG_DVAUTO
    if (det == NULL || auto_last < 0 || auto_det.heard == DV_HEARD_NONE)
        return -1;
    *det = auto_det;
    return 0;
#else
    (void) det;
    return -1;
#endif
}

int dv_link_auto_apply(channel_t *ch)
{
    dvAutoDet_t d;

    if (ch == NULL || ch->mode != OPMODE_AUTO)
        return 0;
    if (dv_link_auto_detected(&d) != 0 || d.freq != ch->rx_frequency)
        return 0;
    switch (d.heard) {
    case DV_HEARD_FM:
        ch->mode = OPMODE_FM;
        break;
    case DV_HEARD_DSTAR:
        ch->mode = OPMODE_DSTAR;
        memcpy(ch->dstar_ur, "CQCQCQ  ", 8);
        if (d.dstar_rpt1[0] > ' ') {
            memcpy(ch->dstar_rpt1, d.dstar_rpt1, 8);
            memcpy(ch->dstar_rpt2, d.dstar_rpt2, 8);
        } else {
            memcpy(ch->dstar_rpt1, "DIRECT  ", 8);
            memcpy(ch->dstar_rpt2, "DIRECT  ", 8);
        }
        break;
    case DV_HEARD_NXDN:
        /* The Auto mode hears NXDN 6.25 kHz only. */
        ch->mode = OPMODE_NXDN;
        ch->nxdn_ran = d.nxdn_ran;
        ch->nxdn_96 = 0;
        if (d.nxdn_dst != 0)
            ch->nxdn_dst = d.nxdn_dst;
        break;
    case DV_HEARD_YSF:
        ch->mode = OPMODE_YSF;
        ch->ysf_rx_dgid = d.ysf_dgid;
        ch->ysf_tx_dgid = d.ysf_dgid;
        break;
    case DV_HEARD_M17:
        /* The module heard, else the channel's own; CAN the channel's. */
        ch->mode = OPMODE_M17;
        if (d.m17_module != 0)
            channel_m17_set_module(ch, d.m17_module);
        break;
#ifdef AUTO_P25
    case DV_HEARD_P25:
        /* P25's NAC rides the NXDN source field */
        ch->mode = OPMODE_P25;
        ch->nxdn_src = d.p25_nac;
        break;
#endif
    case DV_HEARD_DMR:
        ch->mode = OPMODE_DMR;
        ch->nxdn_ran = 0;      /* no receive list */
        if (d.dmr_flags & 0x80u) {
            ch->nxdn_96 = d.dmr_flags;
            ch->dpmr_called = d.dmr_tg;
        }
        break;
    default:
        return 0;
    }
    return 1;
}

void dv_link_auto_m17_module(char module)
{
#if defined(CONFIG_DVAUTO) && defined(CONFIG_YSF)
    if (module != 0 && auto_last == AUTO_LAST_M17 &&
        auto_det.heard == DV_HEARD_M17 && auto_det.m17_module != module) {
        auto_det.m17_module = module;
#if defined(PLATFORM_C62)
        printf("dv auto: M17 module %c\n", module);
#endif
    }
#else
    (void) module;
#endif
}

int dv_link_take_pcm(int16_t *dst)
{
    if (pcm_n <= 0 || dst == NULL)
        return -1;
    memcpy(dst, pcm_q[pcm_r], sizeof(pcm_q[0]));
    pcm_r = (pcm_r + 1) & 3;
    pcm_n--;
    return 0;
}
