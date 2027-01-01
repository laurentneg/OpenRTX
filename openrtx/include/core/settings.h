/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SETTINGS_H
#define SETTINGS_H

#include "hwconfig.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    TIMER_OFF =  0,
    TIMER_5S  =  1,
    TIMER_10S =  2,
    TIMER_15S =  3,
    TIMER_20S =  4,
    TIMER_25S =  5,
    TIMER_30S =  6,
    TIMER_1M  =  7,
    TIMER_2M  =  8,
    TIMER_3M  =  9,
    TIMER_4M  = 10,
    TIMER_5M  = 11,
    TIMER_15M = 12,
    TIMER_30M = 13,
    TIMER_45M = 14,
    TIMER_1H  = 15
}
display_timer_t;

/**
 * Channel / VFO main-screen display mode.
 */
typedef enum
{
    CH_DISPLAY_FREQ = 0,       // Frequency only
    CH_DISPLAY_LABEL,          // Label only (bank-index + name in MEM)
    CH_DISPLAY_LABEL_FREQ,     // Label + frequency (saved value 2)
    CH_DISPLAY_NUM,            // Channel number only, large
    CH_DISPLAY_LABEL_NUM,      // Label + channel number
    CH_DISPLAY_LABEL_FREQ_NUM, // Label + frequency + number
    CH_DISPLAY_COUNT
}
ch_display_t;

/**
 * Main-screen header. Compact puts the mode, a small S-meter and the
 * battery on one line and drops the S-meter at the bottom.
 */
typedef enum
{
    HEADER_FULL    = 0,
    HEADER_COMPACT = 1
}
header_style_t;

/**
 * Dual-watch dwell time while the inactive side is quiet.
 */
typedef enum
{
    DW_HOLD_500MS = 0,
    DW_HOLD_1S    = 1,
    DW_HOLD_2S    = 2
}
dw_hold_t;

/**
 * Scan settings (Menu > Scan). Zero is the default, so settings saved
 * before they existed read as the defaults.
 */
typedef enum
{
    SCAN_RESUME_5S    = 0,
    SCAN_RESUME_2S    = 1,
    SCAN_RESUME_NEVER = 2
}
scan_resume_t;

/*
 * No longer used: the VFO scan covers the default range of
 * core/scan_ranges.h. Kept so that the settings keep their layout.
 */
typedef enum
{
    SCAN_RANGE_1MHZ = 0,   /* VFO +-1 MHz                     */
    SCAN_RANGE_5MHZ = 1,   /* VFO +-5 MHz                     */
    SCAN_RANGE_BAND = 2    /* the amateur band around the VFO */
}
scan_range_t;

typedef struct
{
    uint8_t brightness;           // Display brightness
    uint8_t contrast;             // Display contrast
    uint8_t sqlLevel;             // Squelch level
    uint8_t voxLevel;             // Vox level
    int8_t  utc_timezone;         // Timezone, in units of half hours
    bool    gps_enabled;          // GPS active
    char    callsign[10];         // Plaintext callsign
    uint8_t display_timer   : 4,  // Standby timer
            m17_can         : 4;  // M17 CAN
    uint8_t vpLevel         : 3,  // Voice prompt level
            vpPhoneticSpell : 1,  // Phonetic spell enabled
            macroMenuLatch  : 1,  // Automatic latch of macro menu
            tetraAfcOff     : 1,  // TETRA frequency correction off
            extendedRx      : 1,  // C62 wide RX (18-620, 840-1300)
            _reserved       : 1;
    bool    m17_can_rx;           // Check M17 CAN on RX
    char    m17_dest[10];         // M17 destination
    bool    showBatteryIcon;      // Battery display true: icon, false: percentage
    bool    gpsSetTime;           // Use GPS to ajust RTC time
    char    M17_meta_text[53];    // M17 Meta Text to send
    int16_t tetraAfcOffset;       // TETRA frequency correction learned, Hz
    uint8_t ch_display;           // ch_display_t
    uint8_t dual_watch;           // dw_mode_t: 0 off, 1 Recv, 2 Disp
    uint8_t dw_hold;              // dw_hold_t
    uint8_t kbd_timer       : 4,  // Keypad light, same scale as display_timer
            tone_burst      : 3,  // FM tone burst, index in tone_burst_hz
            _reserved2      : 1;  // (bits of the old kbd_timer byte)
    uint8_t spectrum_bins;        // Spectrum columns, see spectrum_bins_valid
    uint8_t spectrum_jump;        // Spectrum P1/P2 long-press jump, in steps
    uint8_t header_style;         // header_style_t
    uint8_t _reserved_style : 2,  // was the Classic/Modern style
            header_set      : 1,  // header_style chosen in the menu
            scan_carrier    : 1,  // Scan stops on a carrier, not a signal
            scan_resume     : 2,  // scan_resume_t
            scan_range      : 2;  // scan_range_t
    /* DMR Super62 RX/TX (appended; 0 = defaults) */
    uint8_t  dmrSlotFilter;       // DMR Moni TS: 3 both slots, else the channel TS
    uint8_t  dmrTxCc;             // colour code + 1, 0 = CC1
    uint32_t dmrTxTg;             // talkgroup, 0 = built-in default
    uint32_t dmrTxId;             // radio ID, 0 = state.dmr.my_id / default
    /* P25 RX */
    uint8_t  p25NoFollow   : 1,   // trunked: stay on control channel
             p25HideEnc    : 1,   // encrypted calls not shown/played
             p25Listed     : 1,   // trunked: only listed talkgroups
             spectrum_view : 2,   // spec_view_t: spectrum, waterfall, both
             specSqlOn     : 1,   // spectrum squelch bar shown, stops the sweep
             micNoiseOff   : 1,   // digital: noise between words left as is
             _p25Reserved  : 1;
    /*
     * Transmit frequency correction, every mode, in 10 Hz steps
     * (Settings > Radio > TX Freq Corr). It moves the transmitter only,
     * to match a hotspot or receiver that is off frequency; the repeater
     * offset is the channel's. Appended: older saves read 0, no change.
     */
    int8_t   txFreqCorr;
    /*
     * VFO B on a memory channel, kept across power off (side A has
     * nvm_writeUiChannelState()). Bit 7 set once written, bit 0 on a
     * channel, bits 1 to 6 its bank + 1 (0: all the channels);
     * dwMemIndex its index, a rank in that bank if any. Appended: older
     * saves read 0.
     */
    uint8_t  dwMem;
    uint16_t dwMemIndex;
    /*
     * Microphone gains of the transmitter, dB (Settings > Radio,
     * core/mic_gain.h): micGain for FM (Mic Gain FM), micGainDig for
     * every digital voice mode, M17 included (Mic Gain Dig). Appended:
     * older saves read 0, the level the radio always had.
     */
    int8_t   micGain;
    int8_t   micGainDig;
    /*
     * Spectrum squelch bar, dBm (specSqlOn: in use). Appended: older
     * saves read 0, sanitised to SPECTRUM_SQL_DEFAULT_DBM at boot.
     */
    int8_t   specSql;
    /*
     * Long press of the keypad digits, 6 bits a key (core/key_actions.h).
     * Appended: older saves read 0, no action.
     */
    uint8_t  key_actions[6];
    /*
     * DMR through a repeater (Settings > Digital > DMR): Reply hold, how
     * long the call heard is kept after it, played, shown and answered by
     * a PTT whatever the other timeslot does (dmr_hold_ms()); Other TS,
     * the other timeslot's call shown smaller (dmrOtherTsOff: not).
     * Appended: older saves read 0, 5 s and shown.
     */
    uint8_t  dmrHold       : 6,
             dmrOtherTsOff : 1,
             _dmrReserved  : 1;
}
__attribute__((packed)) settings_t;

/* Reply hold, settings.dmrHold: 0 the default, 1 to 30 s, else off */
#define DMR_HOLD_DEFAULT_S 5
#define DMR_HOLD_MAX_S     30
#define DMR_HOLD_OFF       63

/* The reply hold in ms, 0 for off */
static inline uint32_t dmr_hold_ms(uint8_t v)
{
    if (v == 0)
        return DMR_HOLD_DEFAULT_S * 1000u;
    if (v > DMR_HOLD_MAX_S)
        return 0;
    return (uint32_t) v * 1000u;
}

/*
 * Spectrum analyser columns. Always odd, so the centre lands on a column.
 * A screen narrower than the count leaves the larger values out.
 */
#define SPECTRUM_BINS_DEFAULT 79
#define SPECTRUM_JUMP_DEFAULT 15
#define SPECTRUM_JUMP_MIN     2
#define SPECTRUM_JUMP_MAX     50

/* Spectrum analyser view, settings.spectrum_view. */
typedef enum
{
    SPEC_VIEW_SPECTRUM = 0,       // bars only
    SPEC_VIEW_WATERFALL,          // waterfall only
    SPEC_VIEW_BOTH,               // bars above the waterfall
    SPEC_VIEW_COUNT
}
spec_view_t;

static const settings_t default_settings =
{
    100,                          // Brightness
#ifdef CONFIG_SCREEN_CONTRAST
    CONFIG_DEFAULT_CONTRAST,      // Contrast
#else
    255,                          // Contrast
#endif
    3,                            // Squelch level, 3 = S3
    0,                            // Vox level
    0,                            // UTC Timezone
    false,                        // GPS enabled
    "N0CALL",                     // Default callsign
    TIMER_30S,                    // 30 seconds
    0,                            // M17 CAN
    0,                            // Voice prompts off
    0,                            // Phonetic spell off
    1,                            // Automatic latch of macro menu enabled
    0,                            // TETRA frequency correction on
    0,                            // Extended RX off
    0,                            // not used
    false,                        // Check M17 CAN on RX
    "",                           // Empty M17 destination
    false,                        // Display battery icon
    false,                        // Update RTC with GPS
    "OpenRTX",                    // Default M17 meta text
    0,                            // No TETRA frequency correction learned
    CH_DISPLAY_LABEL_FREQ,        // Show label + frequency
    0,                            // Dual watch off
    DW_HOLD_1S,                   // 1 s dwell
    TIMER_30S,                    // Keypad light, 30 seconds
    0,                            // Tone burst 1750 Hz
    0,                            // not used
    SPECTRUM_BINS_DEFAULT,        // Spectrum columns
    SPECTRUM_JUMP_DEFAULT,        // Spectrum long-press jump, in steps
    HEADER_FULL,                  // Full header and bottom S-meter
    0,                            // not used (was the style)
    0,                            // Header compact until chosen
    0,                            // Scan stops on a valid signal
    SCAN_RESUME_5S,               // Scan goes on after 5 s of silence
    SCAN_RANGE_1MHZ,              // VFO scan +-1 MHz
    0,                            // DMR both timeslots
    0,                            // DMR TX CC default
    0,                            // DMR TX TG default
    0,                            // DMR TX ID default
    0,                            // P25 follow trunked calls
    0,                            // P25 show encrypted
    0,                            // P25 all talkgroups
    SPEC_VIEW_SPECTRUM,           // Spectrum bars only
    0,                            // No spectrum squelch bar
    0,                            // not used
    0,                            // No TX frequency correction
    0,                            // VFO B not on a channel
    0,                            // VFO B channel index
    0,                            // Mic gain FM 0 dB, the radio's own level
    0,                            // Mic gain digital 0 dB, likewise
    0,                            // Spectrum squelch, sanitised at boot
    { 0 },                        // No long-press shortcuts
    0,                            // DMR reply hold 5 s
    0,                            // DMR other timeslot shown
    0,                            // not used
};

/* TX frequency correction limits, in 10 Hz steps: +-1250 Hz. */
#define TX_FREQ_CORR_MAX  125
#define TX_FREQ_CORR_STEP 10

/* The correction in Hz, an out-of-range value counting as none. */
static inline int32_t tx_freq_corr_hz(int8_t steps)
{
    if (steps < -TX_FREQ_CORR_MAX || steps > TX_FREQ_CORR_MAX)
        return 0;
    return (int32_t) steps * TX_FREQ_CORR_STEP;
}

/*
 * FM repeater tone burst, sent with PTT + MONI. 1750 Hz is the
 * European standard; the others open some repeaters elsewhere. Only a
 * radio whose tone generator is programmable offers the choice.
 */
#define TONE_BURST_COUNT 4

static inline uint16_t tone_burst_freq(uint8_t index)
{
    switch (index % TONE_BURST_COUNT)
    {
        case 1:
            return 2100;
        case 2:
            return 1000;
        case 3:
            return 1450;
        default:
            return 1750;
    }
}

#endif /* SETTINGS_H */
