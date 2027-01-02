/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The graphical user interface (GUI) works by splitting the screen in
 * horizontal rows, with row height depending on vertical resolution.
 *
 * The general screen layout is composed by an upper status bar at the
 * top of the screen and a lower status bar at the bottom.
 * The central portion of the screen is filled by two big text/number rows
 * And a small row.
 *
 * Below is shown the row height for two common display densities.
 *
 *        160x128 display (MD380)            Recommended font size
 *      ┌─────────────────────────┐
 *      │  top_status_bar (16px)  │  8 pt (11 px) font with 2 px vertical padding
 *      │      top_pad (4px)      │  4 px padding
 *      │      Line 1 (20px)      │  8 pt (11 px) font with 4 px vertical padding
 *      │      Line 2 (20px)      │  8 pt (11 px) font with 4 px vertical padding
 *      │                         │
 *      │      Line 3 (40px)      │  16 pt (xx px) font with 6 px vertical padding
 *      │ RSSI+squelch bar (20px) │  20 px
 *      │      bottom_pad (4px)   │  4 px padding
 *      └─────────────────────────┘
 *
 *         128x64 display (GD-77)
 *      ┌─────────────────────────┐
 *      │  top_status_bar (11 px) │  6 pt (9 px) font with 1 px vertical padding
 *      │      top_pad (1px)      │  1 px padding
 *      │      Line 1 (10px)      │  6 pt (9 px) font without vertical padding
 *      │      Line 2 (10px)      │  6 pt (9 px) font with 2 px vertical padding
 *      │      Line 3 (18px)      │  12 pt (xx px) font with 0 px vertical padding
 *      │ RSSI+squelch bar (11px) │  11 px
 *      │      bottom_pad (1px)   │  1 px padding
 *      └─────────────────────────┘
 *
 *         128x48 display (RD-5R)
 *      ┌─────────────────────────┐
 *      │  top_status_bar (11 px) │  6 pt (9 px) font with 1 px vertical padding
 *      ├─────────────────────────┤  1 px line
 *      │      Line 2 (10px)      │  8 pt (11 px) font with 4 px vertical padding
 *      │      Line 3 (18px)      │  8 pt (11 px) font with 4 px vertical padding
 *      └─────────────────────────┘
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include "ui/ui_default.h"
#include "rtx/rtx.h"
#include "interfaces/platform.h"
#include "interfaces/display.h"
#include "interfaces/cps_io.h"
#include "interfaces/nvmem.h"
#include "interfaces/delays.h"
#include <string.h>
#include "core/battery.h"
#include "core/fm_tone.h"
#include "core/mem_step.h"
#include "core/input.h"
#include "core/utils.h"
#include "hwconfig.h"
#include "core/voicePromptUtils.h"
#include "core/beeps.h"
#include "core/dual_watch.h"
#include "core/freq_dir.h"
#include "core/key_actions.h"
#include "core/freq_step.h"
#include "core/spectrum.h"
#include "core/close_call.h"
#include "core/mic_gain.h"
#include "core/freq_limits.h"
#include "core/chan_plans.h"
#include "core/chan_step.h"
#include "core/chan_dst.h"
#include "core/roam.h"
#include "core/roam_chan.h"
#include "ui/ui_contacts.h"
#include "ui/ui_identities.h"
#include "ui/ui_ranges.h"
#include "ui/ui_numedit.h"
#include "ui/ui_banks.h"
#include "ui/ui_theme.h"
#include "ui/ui_apps.h"
#ifdef CONFIG_APPS
#include "core/app_host.h"
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
#include "c62_codeplug_link.h"
#endif
#include "core/mem_list.h"
#include "core/scan.h"
#ifdef CONFIG_DVAUTO
#include "rtx/dv_auto.h"
#endif
#ifdef CONFIG_TETRA
#include "protocols/TETRA/TetraStatus.h"
#endif
#include "protocols/YSF/ysf.h"
#include "core/messages.h"
#if defined(CONFIG_DMR_RX)
#include "protocols/DMR/DmrStatus.h"
#endif

/* UI main screen functions, their implementation is in "ui_main.c" */
extern void _ui_drawMainBackground();
extern void _ui_drawMainTop(ui_state_t* ui_state);
extern void _ui_drawVFOMiddle();
extern void _ui_drawMEMMiddle();
extern void _ui_drawVFOBottom();
extern void _ui_drawMEMBottom();
extern void _ui_drawMainVFO(ui_state_t* ui_state);
extern void _ui_drawMainVFOInput(ui_state_t* ui_state);
extern void _ui_drawMainMEM(ui_state_t* ui_state);
extern void _ui_drawSpectrum(ui_state_t* ui_state);
extern void _ui_spectrumNamesReset(void);
extern void _ui_drawCloseCall(void);
/* UI menu functions, their implementation is in "ui_menu.c" */
extern void _ui_drawMenuTop(ui_state_t* ui_state);
extern void _ui_drawMenuBank(ui_state_t* ui_state);
extern void _ui_drawMenuChannel(ui_state_t* ui_state);
extern void _ui_drawMenuContacts(ui_state_t* ui_state);
#ifdef CONFIG_GPS
extern void _ui_drawMenuGPS();
extern void _ui_drawSettingsGPS(ui_state_t* ui_state);
#endif
extern void _ui_drawSettingsAccessibility(ui_state_t* ui_state);
extern void _ui_drawMenuSettings(ui_state_t* ui_state);
extern void _ui_drawMenuBackupRestore(ui_state_t* ui_state);
extern void _ui_drawMenuBackup(ui_state_t* ui_state);
extern void _ui_drawMenuRestore(ui_state_t* ui_state);
extern void _ui_drawMenuInfo(ui_state_t* ui_state);
extern void _ui_drawMenuAbout(ui_state_t* ui_state);
#ifdef CONFIG_RTC
extern void _ui_drawSettingsTimeDate();
extern void _ui_drawSettingsTimeDateSet(ui_state_t* ui_state);
#endif
extern void _ui_drawSettingsDisplay(ui_state_t* ui_state);
extern void _ui_drawSettingsKeys(ui_state_t* ui_state);
extern void _ui_drawSettingsKeyEdit(uint8_t digit, keyAction_t act);
extern void _ui_drawSettingsM17(ui_state_t* ui_state);
extern void _ui_drawSettingsFM(ui_state_t* ui_state);
extern void _ui_drawMenuScan(ui_state_t* ui_state);
extern void _ui_drawMenuList(uint16_t selected,
                             int (*getCurrentEntry)(char *buf, uint8_t max_len,
                                                    uint16_t index));
extern void _ui_drawSettingsDigital(ui_state_t* ui_state);
extern void _ui_drawSettingsDvPage(ui_state_t* ui_state);
#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
extern void _ui_drawSettingsTetra(ui_state_t* ui_state);
#endif
extern void _ui_drawSettingsVoicePrompts(ui_state_t* ui_state);
extern void _ui_drawSettingsReset2Defaults(ui_state_t* ui_state);
extern void _ui_drawSettingsRadio(ui_state_t* ui_state);
#ifdef CONFIG_TETRA
extern void _ui_drawSettingsTetra(ui_state_t* ui_state);
extern void _ui_drawSettingsTetraGroups(ui_state_t* ui_state);
extern void _ui_drawSettingsTetraLists(ui_state_t* ui_state);
extern void _ui_drawSettingsTetraListEdit(ui_state_t* ui_state);
#endif
extern void _ui_drawChannelSave(ui_state_t* ui_state);
extern void _ui_drawChannelDelete(ui_state_t* ui_state);
extern void _ui_drawChannelEdit(ui_state_t* ui_state);
extern uint8_t _ui_channelEditFieldCount(const channel_t *ch);
extern uint8_t _ui_channelEditFieldId(const channel_t *ch, uint8_t index);
extern uint8_t _ui_channelEditFieldRow(const channel_t *ch, uint8_t field);
extern bool _ui_labelScrollDue(void);
#ifdef CONFIG_TETRA
extern void _ui_drawSettingsTetraListDelete(ui_state_t* ui_state);
extern void _ui_drawSettingsDmr(ui_state_t* ui_state);
#ifdef CONFIG_P25_RX
extern void _ui_drawSettingsP25(ui_state_t* ui_state);
#endif
extern void _ui_drawSettingsDmrContacts(ui_state_t* ui_state);
extern void _ui_drawSettingsDmrContactEdit(ui_state_t* ui_state);
extern void _ui_drawSettingsDmrLists(ui_state_t* ui_state);
extern void _ui_drawSettingsDmrListEdit(ui_state_t* ui_state);
#endif
extern bool _ui_drawMacroMenu(ui_state_t* ui_state);
extern bool _ui_callCardDue(void);
extern bool _ui_scanAnimDue(void);
extern void _ui_reset_menu_anouncement_tracking();
/* UI messages functions, their implementation is in "ui_messages.c" */
#ifdef CONFIG_MESSAGES
extern void _ui_drawMessagesList(ui_state_t *ui_state);
extern void _ui_drawMessagesDetail(ui_state_t *ui_state);
extern void _ui_drawMessagesCompose(ui_state_t *ui_state);
extern void _ui_fsmMessagesList(ui_state_t *ui_state, kbd_msg_t msg);
extern void _ui_fsmMessagesDetail(ui_state_t *ui_state, kbd_msg_t msg);
extern void _ui_fsmMessagesCompose(ui_state_t *ui_state, kbd_msg_t msg);
extern void _ui_endCompose(ui_state_t *ui_state);
#endif
// TODO: get these from ui strings / currentLanguage
const char *menu_items[] =
{
    "Banks",
    "Channels",
    "Contacts",
#ifdef CONFIG_GPS
    "GPS",
#endif
#ifdef CONFIG_MESSAGES
    "Messages",
#endif
    "Settings",
    "Spectrum",
    "Close Call",
    "Scan",
#ifdef UI_APPS
    "Apps",
#endif
    "Info",             /* Info and About stay last */
    "About"
};

const char *settings_items[] =
{
    "Display",
#ifdef CONFIG_RTC
    "Time & Date",
#endif
#ifdef CONFIG_GPS
    "GPS",
#endif
    "Radio",
    "FM",
    "Digital",
    "Accessibility",
    "Key Shortcuts",
    "Default Settings"
};

const char *display_items[] =
{
#ifdef CONFIG_SCREEN_BRIGHTNESS
    "Brightness",
#endif
#ifdef CONFIG_SCREEN_CONTRAST
    "Contrast",
#endif
    "Timer",
    "Keypad",
    "Battery Icon",
    "Ch Display",
    "Header"
};

#ifdef CONFIG_GPS
const char *settings_gps_items[] =
{
    "GPS Enabled",
#ifdef CONFIG_RTC
    "GPS Set Time",
    "UTC Timezone"
#endif
};
#endif

const char *settings_radio_items[] =
{
    "Offset",
    "Direction",
    "Step",
    "Dual Watch",
    "DW Hold",
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    "Extended RX",
    "Tone Burst",
#endif
    "Spectrum Cols",
    "Spectrum Jump",
    "Spec. View",
    "TX Freq Corr",
    "Mic Gain FM",
    "Mic Gain Dig",
    "Mic Noise Red",
    "Reverse",
    "Mono",
};

const char * settings_m17_items[] =
{
    "Meta Txt",
    "CAN",
    "CAN RX Check"
};

#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
const char *settings_tetra_items[] =
{
    "AFC",
};
#endif

const char* settings_fm_items[] =
{
    "RX Tone",
    "RX Value",
    "TX Tone",
    "TX Value",
    "Bandwidth"
};

const char * settings_accessibility_items[] =
{
    "Macro Latch",
    "Voice",
    "Phonetic"
};

const char *backup_restore_items[] =
{
    "Backup",
    "Restore"
};

const char *info_items[] =
{
    "",
    "Bat. Voltage",
    "Bat. Charge",
    "RSSI",
    "Used heap",
    "Band",
    "VHF",
    "UHF",
    "Hw Version",
#ifdef PLATFORM_C62
    "Charge Input",
    "Charge Off",
#endif
#ifdef PLATFORM_TTWRPLUS
    "Radio",
    "Radio FW",
#endif
};

const char *authors[] =
{
    "Niccolo' IU2KIN",
    "Silvano IU2KWO",
    "Federico IU2NUO",
    "Fred IU2NRO",
    "Joseph VK7JS",
    "Morgan ON4MOD",
    "Marco DM4RCO"
};

static const char *symbols_ITU_T_E161[] =
{
    " 0",
    ",.?1",
    "abc2ABC",
    "def3DEF",
    "ghi4GHI",
    "jkl5JKL",
    "mno6MNO",
    "pqrs7PQRS",
    "tuv8TUV",
    "wxyz9WXYZ",
    "-/*",
    "#"
};

static const char *symbols_ITU_T_E161_callsign[] =
{
    "0 ",
    "1",
    "ABC2",
    "DEF3",
    "GHI4",
    "JKL5",
    "MNO6",
    "PQRS7",
    "TUV8",
    "WXYZ9",
    "-/",
    ""
};

// Calculate number of menu entries
const uint8_t menu_num = sizeof(menu_items)/sizeof(menu_items[0]);
const uint8_t settings_num = sizeof(settings_items)/sizeof(settings_items[0]);
const uint8_t display_num = sizeof(display_items)/sizeof(display_items[0]);
#ifdef CONFIG_GPS
const uint8_t settings_gps_num = sizeof(settings_gps_items)/sizeof(settings_gps_items[0]);
#endif
const uint8_t settings_radio_num = sizeof(settings_radio_items)/sizeof(settings_radio_items[0]);
#ifdef CONFIG_M17
const uint8_t settings_m17_num = sizeof(settings_m17_items)/sizeof(settings_m17_items[0]);
#endif
const uint8_t settings_fm_num = sizeof(settings_fm_items) / sizeof(settings_fm_items[0]);
#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
const uint8_t settings_tetra_num = sizeof(settings_tetra_items) / sizeof(settings_tetra_items[0]);
#endif
const uint8_t settings_accessibility_num = sizeof(settings_accessibility_items)/sizeof(settings_accessibility_items[0]);
const uint8_t backup_restore_num = sizeof(backup_restore_items)/sizeof(backup_restore_items[0]);
const uint8_t info_num = sizeof(info_items)/sizeof(info_items[0]);
const uint8_t author_num = sizeof(authors)/sizeof(authors[0]);

const color_t color_black = {0, 0, 0, 255};
const color_t color_grey = {60, 60, 60, 255};
const color_t color_white = {255, 255, 255, 255};
const color_t yellow_fab413 = {250, 180, 19, 255};
const color_t color_blue = {20, 110, 220, 255};
const color_t color_orange = {235, 140, 30, 255};
const color_t color_green = {30, 175, 75, 255};
const color_t color_red = {220, 40, 45, 255};
const color_t color_dim = {85, 85, 90, 255};

layout_t layout;
state_t last_state;
bool macro_latched;
static ui_state_t ui_state;
static bool macro_menu = false;

/*
 * Dual watch holds on the edited VFO while the quick menu, a menu or an
 * editor is open (called with the state locked, see dual_watch.h).
 */
bool dual_watch_paused(void)
{
    if (macro_menu)
        return true;
    return state.ui_screen != MAIN_VFO && state.ui_screen != MAIN_MEM;
}
/* # that opened M17 dest entry must be released before # clears it. */
static bool m17_hash_released = false;
/* Key-down of 5 is held until release or the long-press spectrum shortcut. */
static bool key5_armed = false;
#ifdef CONFIG_CONTACTS_DB
/*
 * With the last-heard line on screen, OK opens the menu on release and a
 * long OK makes a contact of the station heard.
 */
static bool enter_armed = false;
#endif

/*
 * 4/6 in the spectrum act on release: a short press jumps once, a press
 * held past the long-press time jumps at once, then again every
 * SPEC_REPEAT_MS while the key stays down.
 */
#define SPEC_REPEAT_MS 400
static uint32_t  spec_fkey = 0;        /* KEY_4, KEY_6 or 0 */
static bool      spec_fkey_long = false;
static long long spec_fkey_tick = 0;
/*
 * Squelch bar of the spectrum: * short sets it (Up/Down 1 dB, 2/8
 * 5 dB, # removes it, *, OK or Esc done), * long shows or hides it.
 * The setting closes by itself SPEC_SQL_EDIT_MS after the last key.
 */
#define SPEC_SQL_EDIT_MS 6000
static bool spec_star_armed = false;
static long long spec_sql_tick = 0;
static bool layout_ready = false;
static bool redraw_needed = true;
/*
 * During a transmission or a reception the status refresh (10 Hz) is
 * drawn at most every BUSY_REDRAW_MS: a full screen over SPI takes CPU
 * from the voice codec. A key still redraws at once.
 */
#define BUSY_REDRAW_MS 200
static bool      redraw_key;
static long long last_draw_tick;

static bool standby = false;
static long long last_event_tick = 0;
static bool kbd_lit = true;
static long long last_key_tick = 0;

// UI event queue
static uint8_t evQueue_rdPos;
static uint8_t evQueue_wrPos;
static event_t evQueue[MAX_NUM_EVENTS];


static layout_t layout_full;
static layout_t layout_slim;

/* Menu layout: 11 px title bar, 6 pt title. */
static void _ui_slimLayout(layout_t *slim, const layout_t *full)
{
    int16_t up;

    *slim = *full;
    if (full->top_h <= 11)
        return;
    up = (int16_t)(full->top_h - 11);
    slim->top_h = 11;
    slim->top_font = FONT_SIZE_6PT;
    slim->top_symbol_size = SYMBOLS_SIZE_6PT;
    slim->top_pos.y = (int16_t)(1 + gfx_getFontAscent(FONT_SIZE_6PT));
    slim->line1_pos.y = (int16_t)(slim->line1_pos.y - up);
    slim->line2_pos.y = (int16_t)(slim->line2_pos.y - up);
    slim->line3_pos.y = (int16_t)(slim->line3_pos.y - up);
    slim->line3_large_pos.y = (int16_t)(slim->line3_large_pos.y - up);
    slim->line4_pos.y = (int16_t)(slim->line4_pos.y - up);
}

/*
 * Screens drawn with the slim title bar: the menus. The main screens,
 * the spectrum and the low battery screen keep their layout.
 */
static bool _ui_slimScreen(uint8_t scr)
{
    switch (scr)
    {
        case MAIN_VFO:
        case MAIN_VFO_INPUT:
        case MAIN_MEM:
        case MODE_VFO:
        case MODE_MEM:
        case MAIN_SPECTRUM:
        case LOW_BAT:
            return false;
        default:
            return true;
    }
}

static void _ui_calculateLayout(layout_t *layout)
{
    // Horizontal line height
    static const uint16_t hline_h = 1;
    // Compensate for fonts printing below the start position
    static const uint16_t text_v_offset = 1;

    // Calculate UI layout depending on vertical resolution
    // Tytera MD380, MD-UV380
    #if CONFIG_SCREEN_HEIGHT > 127

    // Height and padding shown in diagram at beginning of file
    static const uint16_t top_h = 16;
    static const uint16_t top_pad = 4;
    static const uint16_t line1_h = 20;
    static const uint16_t line2_h = 20;
    static const uint16_t line3_h = 20;
    static const uint16_t line3_large_h = 40;
    static const uint16_t line4_h = 20;
    static const uint16_t menu_h = 16;
    static const uint16_t bottom_h = 23;
    static const uint16_t bottom_pad = top_pad;
    static const uint16_t status_v_pad = 2;
    static const uint16_t small_line_v_pad = 2;
    static const uint16_t big_line_v_pad = 6;
    static const uint16_t horizontal_pad = 4;

    // Top bar font: 8 pt
    static const fontSize_t   top_font = FONT_SIZE_8PT;
    static const symbolSize_t top_symbol_size = SYMBOLS_SIZE_8PT;
    // Text line font: 8 pt
    static const fontSize_t line1_font = FONT_SIZE_8PT;
    static const symbolSize_t line1_symbol_size = SYMBOLS_SIZE_8PT;
    static const fontSize_t line2_font = FONT_SIZE_8PT;
    static const symbolSize_t line2_symbol_size = SYMBOLS_SIZE_8PT;
    static const fontSize_t line3_font = FONT_SIZE_8PT;
    static const symbolSize_t line3_symbol_size = SYMBOLS_SIZE_8PT;
    static const fontSize_t line4_font = FONT_SIZE_8PT;
    static const symbolSize_t line4_symbol_size = SYMBOLS_SIZE_8PT;
    // Message font
    const fontSize_t message_font = FONT_SIZE_6PT;
    // Frequency line font: 16 pt
    static const fontSize_t line3_large_font = FONT_SIZE_16PT;
    // Bottom bar font: 8 pt
    static const fontSize_t bottom_font = FONT_SIZE_8PT;
    // TimeDate/Frequency input font
    static const fontSize_t input_font = FONT_SIZE_12PT;
    // Menu font
    static const fontSize_t menu_font = FONT_SIZE_8PT;

    // Radioddity GD-77
    #elif CONFIG_SCREEN_HEIGHT > 63

    // Height and padding shown in diagram at beginning of file
    static const uint16_t top_h = 11;
    static const uint16_t top_pad = 1;
    static const uint16_t line1_h = 10;
    static const uint16_t line2_h = 10;
    static const uint16_t line3_h = 10;
    static const uint16_t line3_large_h = 16;
    static const uint16_t line4_h = 10;
    static const uint16_t menu_h = 10;
    static const uint16_t bottom_h = 15;
    static const uint16_t bottom_pad = 0;
    static const uint16_t status_v_pad = 1;
    static const uint16_t small_line_v_pad = 1;
    static const uint16_t big_line_v_pad = 0;
    static const uint16_t horizontal_pad = 4;

    // Top bar font: 6 pt
    static const fontSize_t   top_font = FONT_SIZE_6PT;
    static const symbolSize_t top_symbol_size = SYMBOLS_SIZE_6PT;
    // Middle line fonts: 5, 8, 8 pt
    static const fontSize_t line1_font = FONT_SIZE_6PT;
    static const symbolSize_t line1_symbol_size = SYMBOLS_SIZE_6PT;
    static const fontSize_t line2_font = FONT_SIZE_6PT;
    static const symbolSize_t line2_symbol_size = SYMBOLS_SIZE_6PT;
    static const fontSize_t line3_font = FONT_SIZE_6PT;
    static const symbolSize_t line3_symbol_size = SYMBOLS_SIZE_6PT;
    static const fontSize_t line3_large_font = FONT_SIZE_10PT;
    static const fontSize_t line4_font = FONT_SIZE_6PT;
    static const symbolSize_t line4_symbol_size = SYMBOLS_SIZE_6PT;
    // Message font
    const fontSize_t message_font = FONT_SIZE_6PT;
    // Bottom bar font: 6 pt
    static const fontSize_t bottom_font = FONT_SIZE_6PT;
    // TimeDate/Frequency input font
    static const fontSize_t input_font = FONT_SIZE_8PT;
    // Menu font
    static const fontSize_t menu_font = FONT_SIZE_6PT;

    // Radioddity RD-5R
    #elif CONFIG_SCREEN_HEIGHT > 47

    // Height and padding shown in diagram at beginning of file
    static const uint16_t top_h = 11;
    static const uint16_t top_pad = 1;
    static const uint16_t line1_h = 0;
    static const uint16_t line2_h = 10;
    static const uint16_t line3_h = 10;
    static const uint16_t line3_large_h = 18;
    static const uint16_t line4_h = 10;
    static const uint16_t menu_h = 10;
    static const uint16_t bottom_h = 0;
    static const uint16_t bottom_pad = 0;
    static const uint16_t status_v_pad = 1;
    static const uint16_t small_line_v_pad = 1;
    static const uint16_t big_line_v_pad = 0;
    static const uint16_t horizontal_pad = 4;

    // Top bar font: 6 pt
    static const fontSize_t   top_font = FONT_SIZE_6PT;
    static const symbolSize_t top_symbol_size = SYMBOLS_SIZE_6PT;
    // Middle line fonts: 16, 16
    static const fontSize_t line2_font = FONT_SIZE_6PT;
    static const fontSize_t line3_font = FONT_SIZE_6PT;
    static const fontSize_t line4_font = FONT_SIZE_6PT;
    static const fontSize_t line3_large_font = FONT_SIZE_12PT;
    // TimeDate/Frequency input font
    static const fontSize_t input_font = FONT_SIZE_8PT;
    // Menu font
    static const fontSize_t menu_font = FONT_SIZE_6PT;
    // Message font
    const fontSize_t message_font = FONT_SIZE_6PT;
    // Not present on this resolution
    static const fontSize_t line1_font = 0;
    static const fontSize_t bottom_font = 0;

    #else
    #error Unsupported vertical resolution!
    #endif

    // Calculate printing positions
    static const uint16_t top_pos   = top_h - status_v_pad - text_v_offset;
    static const uint16_t line1_pos = top_h + top_pad + line1_h - small_line_v_pad - text_v_offset;
    static const uint16_t line2_pos = top_h + top_pad + line1_h + line2_h - small_line_v_pad - text_v_offset;
    static const uint16_t line3_pos = top_h + top_pad + line1_h + line2_h + line3_h - small_line_v_pad - text_v_offset;
    static const uint16_t line4_pos = top_h + top_pad + line1_h + line2_h + line3_h + line4_h - small_line_v_pad - text_v_offset;
    static const uint16_t line3_large_pos = top_h + top_pad + line1_h + line2_h + line3_large_h - big_line_v_pad - text_v_offset;
    static const uint16_t bottom_pos = CONFIG_SCREEN_HEIGHT - bottom_pad - status_v_pad - text_v_offset;

    layout_t new_layout =
    {
        hline_h,
        top_h,
        line1_h,
        line2_h,
        line3_h,
        line3_large_h,
        line4_h,
        menu_h,
        bottom_h,
        bottom_pad,
        status_v_pad,
        horizontal_pad,
        text_v_offset,
        {horizontal_pad, top_pos},
        {horizontal_pad, line1_pos},
        {horizontal_pad, line2_pos},
        {horizontal_pad, line3_pos},
        {horizontal_pad, line3_large_pos},
        {horizontal_pad, line4_pos},
        {horizontal_pad, bottom_pos},
        top_font,
        top_symbol_size,
        line1_font,
        line1_symbol_size,
        line2_font,
        line2_symbol_size,
        line3_font,
        line3_symbol_size,
        line3_large_font,
        line4_font,
        line4_symbol_size,
        bottom_font,
        input_font,
        menu_font,
        message_font
    };

    memcpy(layout, &new_layout, sizeof(layout_t));
}

static void _ui_drawLowBatteryScreen()
{
    gfx_clearScreen();
    uint16_t bat_width = CONFIG_SCREEN_WIDTH / 2;
    uint16_t bat_height = CONFIG_SCREEN_HEIGHT / 3;
    point_t bat_pos = {CONFIG_SCREEN_WIDTH / 4, CONFIG_SCREEN_HEIGHT / 8};
    gfx_drawBattery(bat_pos, bat_width, bat_height, 10);
    point_t text_pos_1 = {0, CONFIG_SCREEN_HEIGHT * 2 / 3};
    point_t text_pos_2 = {0, CONFIG_SCREEN_HEIGHT * 2 / 3 + 16};

    gfx_print(text_pos_1,
              FONT_SIZE_6PT,
              TEXT_ALIGN_CENTER,
              color_white,
              currentLanguage->forEmergencyUse);
    gfx_print(text_pos_2,
              FONT_SIZE_6PT,
              TEXT_ALIGN_CENTER,
              color_white,
              currentLanguage->pressAnyButton);
}

static uint8_t _ui_freq_digits(void)
{
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    return freq_entry_digits(state.settings.extendedRx);
#else
    return FREQ_DIGITS;
#endif
}

static freq_t _ui_freq_add_digit(freq_t freq, uint8_t pos, uint8_t number)
{
    uint64_t coefficient = 100;
    uint8_t digits = _ui_freq_digits();
    uint64_t next;
    uint8_t i;

    for (i = 0; i < (uint8_t)(digits - pos); i++)
        coefficient *= 10;
    next = (uint64_t)freq + (uint64_t)number * coefficient;
    if (next > 0xffffffffull)
        next = 0xffffffffull;
    return (freq_t)next;
}

#ifdef CONFIG_RTC
static void _ui_timedate_add_digit(datetime_t *timedate, uint8_t pos,
                                   uint8_t number)
{
    vp_flush();
    vp_queueInteger(number);
    if (pos == 2 || pos == 4)
        vp_queuePrompt(PROMPT_SLASH);
    // just indicates separation of date and time.
    if (pos==6) // start of time.
        vp_queueString("hh:mm", vpAnnounceCommonSymbols|vpAnnounceLessCommonSymbols);
    if (pos == 8)
        vp_queuePrompt(PROMPT_COLON);
    vp_play();

    switch(pos)
    {
        // Set date
        case 1:
            timedate->date += number * 10;
            break;
        case 2:
            timedate->date += number;
            break;
        // Set month
        case 3:
            timedate->month += number * 10;
            break;
        case 4:
            timedate->month += number;
            break;
        // Set year
        case 5:
            timedate->year += number * 10;
            break;
        case 6:
            timedate->year += number;
            break;
        // Set hour
        case 7:
            timedate->hour += number * 10;
            break;
        case 8:
            timedate->hour += number;
            break;
        // Set minute
        case 9:
            timedate->minute += number * 10;
            break;
        case 10:
            timedate->minute += number;
            break;
    }
}
#endif

static bool _ui_freq_check_limits(freq_t freq)
{
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    return freq_rx_allowed(freq, state.settings.extendedRx);
#else
    bool valid = false;
    const hwInfo_t* hwinfo = platform_getHwInfo();
    if(hwinfo->vhf_band)
    {
        // hwInfo_t frequencies are in MHz
        if(freq >= (hwinfo->vhf_minFreq * 1000000) &&
           freq <= (hwinfo->vhf_maxFreq * 1000000))
        valid = true;
    }
    if(hwinfo->uhf_band)
    {
        // hwInfo_t frequencies are in MHz
        if(freq >= (hwinfo->uhf_minFreq * 1000000) &&
           freq <= (hwinfo->uhf_maxFreq * 1000000))
        valid = true;
    }
    return valid;
#endif
}

/**
 * Move one frequency by one VFO step. On the C62 the 620-840 MHz gap
 * is jumped when extended RX is on.
 */
static bool _ui_step_one(freq_t *freq, int dir)
{
    freq_t step = freq_steps[state.step_index];
    freq_t next;

    if (freq == NULL || step == 0)
        return false;
    if (dir < 0 && *freq < step)
        return false;
    if (dir > 0 && *freq > UINT32_MAX - step)
        return false;
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    {
        int32_t delta = freq_step_delta(step, *freq, dir);

        next = freq_rx_step(*freq, delta, state.settings.extendedRx);
    }
#else
    next = (freq_t)((int64_t)*freq + freq_step_delta(step, *freq, dir));
#endif
    if (!_ui_freq_check_limits(next))
        return false;
    *freq = next;
    return true;
}

/**
 * Entering 118.000-136.999 MHz by keypad, or by a step that crosses
 * into that range, selects AM and leaves the frequency where it is.
 */
static void _ui_airband_entered(channel_t *ch, freq_t previous, bool direct)
{
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    bool now = freq_is_airband(ch->rx_frequency);
    bool was = freq_is_airband(previous);

    if (direct ? now : (now && !was))
        ch->mode = OPMODE_AM;
#else
    (void)ch;
    (void)previous;
    (void)direct;
#endif
}

/* A long press on Up/Down moves the VFO by 1 MHz */
#define VFO_BIG_STEP 1000000u

/* Move one frequency by 1 MHz, if the radio receives there. */
static bool _ui_step_big(freq_t *freq, int dir)
{
    freq_t next;

    if (dir < 0 && *freq < VFO_BIG_STEP)
        return false;
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    next = freq_rx_step(*freq, (dir > 0) ? (int32_t) VFO_BIG_STEP
                                         : -(int32_t) VFO_BIG_STEP,
                        state.settings.extendedRx);
#else
    next = (dir > 0) ? (*freq + VFO_BIG_STEP) : (*freq - VFO_BIG_STEP);
#endif
    if (!_ui_freq_check_limits(next))
        return false;
    *freq = next;
    return true;
}

/*
 * Channel plans (core/chan_plans.h): a VFO put in one with a long 5 in
 * the quick menu tunes the plan's channels, receive only. The VFO as it
 * was is kept in RAM and comes back when the plan is left; each plan
 * starts again on its last channel. A VFO tuned to another of the
 * plan's channels (a scan of the plan, a frequency typed) stays in it,
 * on that channel; tuned away from the plan's channels it has left it.
 */
static struct
{
    uint8_t   plan;
    uint16_t  chan;
    bool      saved;
    channel_t ch;       /* The VFO before the plan */
}
plan_vfo[2];
static uint16_t plan_last[CHPLAN_NUM];

/* VFO A (0) or B (1) of a channel of the state, -1 for a memory. */
static int _ui_vfoSide(const channel_t *ch)
{
    channel_t *a;
    channel_t *b;
    int side;

    dual_watch_get_ab(&a, &b);
    if (ch == a)
        side = 0;
    else if (ch == b)
        side = 1;
    else
        return -1;
    if ((ch == &state.channel) ? state.channel_is_mem : state.dw_is_mem)
        return -1;
    return side;
}

/* The plan a VFO is in, CHPLAN_OFF if none (or tuned away from it). */
static uint8_t _ui_planOn(const channel_t *ch)
{
    int side = _ui_vfoSide(ch);
    uint16_t chan;

    if (side < 0 || plan_vfo[side].plan == CHPLAN_OFF)
        return CHPLAN_OFF;
    if (ch->rx_frequency !=
        chanPlan_freq(plan_vfo[side].plan, plan_vfo[side].chan))
    {
        /* Another channel of the plan: a scan of it stopped there */
        if (chanPlan_fromFreq(plan_vfo[side].plan, ch->rx_frequency, &chan))
        {
            plan_vfo[side].chan = chan;
            plan_last[plan_vfo[side].plan] = chan;
            return plan_vfo[side].plan;
        }
        plan_vfo[side].plan = CHPLAN_OFF;
        plan_vfo[side].saved = false;
        return CHPLAN_OFF;
    }
    return plan_vfo[side].plan;
}

/* A VFO in a plan to one of its channels. */
static void _ui_planTune(channel_t *ch, uint16_t chan)
{
    int side = _ui_vfoSide(ch);
    uint8_t plan = plan_vfo[side].plan;

    plan_vfo[side].chan = chan;
    plan_last[plan] = chan;
    ch->rx_frequency = chanPlan_freq(plan, chan);
    ch->tx_frequency = ch->rx_frequency;
}

bool ui_planLabel(const channel_t *ch, char *buf, size_t len)
{
    uint16_t c;

    for (int s = 0; s < 2; s++)
    {
        uint8_t plan = plan_vfo[s].plan;

        if (plan != CHPLAN_OFF &&
            chanPlan_freq(plan, plan_vfo[s].chan) == ch->rx_frequency)
        {
            sniprintf(buf, len, "%s %u", chanPlan_name(plan),
                      (unsigned) plan_vfo[s].chan);
            return true;
        }
    }

    /*
     * A VFO of a plan that a scan left on another of its channels: still
     * in the plan (_ui_planOn takes that channel at the next key), shown
     * as such and not as a plain FM VFO.
     */
    for (int s = 0; s < 2; s++)
    {
        uint8_t plan = plan_vfo[s].plan;

        if (plan != CHPLAN_OFF &&
            chanPlan_fromFreq(plan, ch->rx_frequency, &c))
        {
            sniprintf(buf, len, "%s %u", chanPlan_name(plan), (unsigned) c);
            return true;
        }
    }

    /* A scan of a plan, on one of its channels */
    if (scan_is_on())
    {
        scanView_t v;
        uint16_t chan;

        scan_view(&v);
        if (v.plan != CHPLAN_OFF &&
            chanPlan_fromFreq(v.plan, ch->rx_frequency, &chan))
        {
            sniprintf(buf, len, "%s %u", chanPlan_name(v.plan),
                      (unsigned) chan);
            return true;
        }
    }
    return false;
}

/*
 * Start a scan from the focused channel: a VFO in a channel plan scans
 * the plan's channels.
 */
static bool _ui_channelValidConst(const channel_t *ch);

static bool _ui_scanStart(bool *sync_rtx)
{
    scan_set_plan(_ui_planOn(dual_watch_focus_channel()));
    return scan_start(_ui_channelValidConst, sync_rtx);
}

/** Up/Down on a VFO: one step, or 1 MHz on a long press. */
static bool _ui_step_pair(channel_t *ch, int dir, bool big)
{
    freq_t rx = ch->rx_frequency;
    freq_t tx = ch->tx_frequency;
    freq_t prev = rx;
    uint8_t plan = _ui_planOn(ch);

    /* In a plan: channels, by 10 on a long press */
    if (plan != CHPLAN_OFF)
    {
        _ui_planTune(ch, chanPlan_step(plan, plan_vfo[_ui_vfoSide(ch)].chan,
                                       big ? dir * 10 : dir));
        return true;
    }

    if (big)
    {
        if (!_ui_step_big(&rx, dir) || !_ui_step_big(&tx, dir))
            return false;
    }
    else if (!_ui_step_one(&rx, dir))
        return false;
    else if (freq_steps[state.step_index] == FREQ_STEP_8K33)
    {
        /* Onto the airband grid: TX follows RX, the shift is kept. */
        int64_t tx64 = (int64_t)tx + (int64_t)rx - (int64_t)prev;

        if (tx64 < 0 || tx64 > (int64_t)UINT32_MAX ||
            !_ui_freq_check_limits((freq_t)tx64))
            return false;
        tx = (freq_t)tx64;
    }
    else if (!_ui_step_one(&tx, dir))
        return false;
    ch->rx_frequency = rx;
    ch->tx_frequency = tx;
    _ui_airband_entered(ch, prev, false);
    return true;
}

/*
 * DMR colour code, call type and timeslot live in the spare NXDN byte:
 * CC in bits 0..3, private call in bit 4, TS1 in bit 5 (clear: TS2),
 * bit 7 once set here (else CC 1, group, TS2).
 */
static uint8_t _ui_dmrFlags(const channel_t *ch)
{
    return (ch->nxdn_96 & 0x80u) ? ch->nxdn_96 : (uint8_t) 0x81u;
}

#ifdef CONFIG_DMR
/**
 * Step the DMR called ID through contacts, else by one (for TX TG).
 */
static void _ui_dmrStepTg(channel_t *ch, int dir)
{
    bool priv = (ch->nxdn_96 & 0x90u) == 0x90u;
    uint32_t cur = (ch->dpmr_called & DMR_ID_MAX) |
                   (priv ? DMR_CONTACT_PRIVATE : 0u);
    int at = -1;
    int i;
    int found = 0;

    for (i = 0; i < DMR_CONTACT_MAX; i++)
    {
        if (state.dmr.contacts[i].id != 0 &&
            state.dmr.contacts[i].id == cur)
        {
            at = i;
            break;
        }
    }
    for (i = 0; i < DMR_CONTACT_MAX; i++)
    {
        if (at < 0)
            at = dir > 0 ? 0 : DMR_CONTACT_MAX - 1;
        else
            at = (at + (dir > 0 ? 1 : DMR_CONTACT_MAX - 1)) %
                 DMR_CONTACT_MAX;
        if (state.dmr.contacts[at].id != 0)
        {
            uint32_t id = state.dmr.contacts[at].id;
            uint8_t f = _ui_dmrFlags(ch) & (uint8_t) ~0x10u;

            if (id & DMR_CONTACT_PRIVATE)
                f |= 0x10u;
            ch->nxdn_96 = f;
            ch->dpmr_called = id & DMR_ID_MAX;
            found = 1;
            break;
        }
    }
    if (!found)
    {
        uint32_t id = ch->dpmr_called & DMR_ID_MAX;

        if (dir > 0)
            id = (id >= DMR_ID_MAX) ? 1u : id + 1u;
        else
            id = (id <= 1u) ? DMR_ID_MAX : id - 1u;
        ch->dpmr_called = id;
        ch->nxdn_96 = _ui_dmrFlags(ch);
    }
}
#endif

static void _ui_cycle_mode(channel_t *ch, bool macro)
{
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    if (ch->mode == OPMODE_FM) {
        ch->mode = OPMODE_AM;
        return;
    }
    if (ch->mode == OPMODE_AM) {
        ch->mode = OPMODE_USB;
        return;
    }
    if (ch->mode == OPMODE_USB) {
        ch->mode = OPMODE_LSB;
        return;
    }
    if (ch->mode == OPMODE_LSB) {
#if defined(CONFIG_DSTAR)
        ch->mode = OPMODE_DSTAR;
#elif defined(CONFIG_M17)
        ch->mode = OPMODE_M17;
#else
        ch->mode = OPMODE_FM;
#endif
        return;
    }
#endif
#ifdef CONFIG_DSTAR
    if (ch->mode == OPMODE_DSTAR) {
#ifdef CONFIG_NXDN
        ch->mode = OPMODE_NXDN;
#elif defined(CONFIG_M17)
        ch->mode = OPMODE_M17;
#else
        ch->mode = OPMODE_FM;
#endif
        return;
    }
#endif
#ifdef CONFIG_NXDN
    if (ch->mode == OPMODE_NXDN) {
#ifdef CONFIG_DPMR
        ch->mode = OPMODE_DPMR;
#elif defined(CONFIG_M17)
        ch->mode = OPMODE_M17;
#else
        ch->mode = OPMODE_FM;
#endif
        return;
    }
#endif
#ifdef CONFIG_DPMR
    if (ch->mode == OPMODE_DPMR) {
#ifdef CONFIG_YSF
        ch->mode = OPMODE_YSF;
#elif defined(CONFIG_M17)
        ch->mode = OPMODE_M17;
#else
        ch->mode = OPMODE_FM;
#endif
        return;
    }
#endif
#ifdef CONFIG_YSF
    if (ch->mode == OPMODE_YSF) {
#ifdef CONFIG_DMR
        ch->mode = OPMODE_DMR;
#elif defined(CONFIG_M17)
        ch->mode = OPMODE_M17;
#else
        ch->mode = OPMODE_FM;
#endif
        return;
    }
#endif
#ifdef CONFIG_DMR
    if (ch->mode == OPMODE_DMR) {
#ifdef CONFIG_P25_RX
        ch->mode = OPMODE_P25;
        /* The NXDN source field holds the NAC: the default, any */
        ch->nxdn_src = 0;
#elif defined(CONFIG_M17)
        ch->mode = OPMODE_M17;
#else
        ch->mode = OPMODE_FM;
#endif
        return;
    }
#endif
#ifdef CONFIG_P25_RX
    if (ch->mode == OPMODE_P25) {
#ifdef CONFIG_M17
        ch->mode = OPMODE_M17;
#else
        ch->mode = OPMODE_FM;
#endif
        return;
    }
#endif
#ifdef CONFIG_M17
    if (ch->mode == OPMODE_FM) {
        ch->mode = OPMODE_M17;
        return;
    }
#ifdef CONFIG_TETRA
    if (ch->mode == OPMODE_M17) {
        ch->mode = OPMODE_TETRA;
        if (macro)
            ch->tetra.issi = 0;
        ch->tetra.listen_all = 1;
        ch->tetra.list_index = 0;
        chan_dst_setTetraGssi(ch, 0);
        return;
    }
#endif
#endif
#ifdef CONFIG_DVAUTO
    /* Auto closes the cycle, after the last mode. */
    if (ch->mode != OPMODE_AUTO) {
        ch->mode = OPMODE_AUTO;
        return;
    }
#endif
    ch->mode = OPMODE_FM;
    (void)macro;
}

static bool _ui_channel_valid(channel_t* channel)
{
return _ui_freq_check_limits(channel->rx_frequency) &&
       _ui_freq_check_limits(channel->tx_frequency);
}

static bool _ui_drawDarkOverlay()
{
    color_t alpha_grey = {0, 0, 0, 255};
    point_t origin = {0, 0};
    gfx_drawRect(origin, CONFIG_SCREEN_WIDTH, CONFIG_SCREEN_HEIGHT, alpha_grey, true);
    return true;
}

/**
 * True when the edit-focus side is a loaded memory channel.
 */
static bool _ui_focusIsMem(void)
{
    if (dual_watch_focus_channel() == &state.dw_channel)
        return state.dw_is_mem;
    return state.channel_is_mem;
}

/**
 * Memory index of the edit-focus side (0-based).
 */
static uint16_t _ui_focusMemIndex(void)
{
    if (dual_watch_focus_channel() == &state.dw_channel)
        return state.dw_channel_index;
    return state.channel_index;
}

/**
 * Bank of the edit-focus side: A and B each have their own.
 *
 * @param bank: receives the bank, may be NULL.
 * @return true when the side uses a bank, false for all the channels.
 */
static bool _ui_focusBank(uint16_t *bank)
{
    bool dw = dual_watch_focus_channel() == &state.dw_channel;

    if (bank != NULL)
        *bank = dw ? state.dw_bank : state.bank;
    return dw ? state.dw_bank_enabled : state.bank_enabled;
}

static void _ui_setFocusBank(bool enabled, uint16_t bank)
{
    if (dual_watch_focus_channel() == &state.dw_channel)
    {
        state.dw_bank_enabled = enabled;
        state.dw_bank = enabled ? bank : 0;
    }
    else
    {
        state.bank_enabled = enabled;
        state.bank = enabled ? bank : 0;
    }
}

/*
 * Memory index of a channel, by its number, on the edit-focus side. A
 * channel that is not in the side's bank puts it back on all of them.
 */
static uint16_t _ui_focusIndexOf(uint16_t ch)
{
    uint16_t bank;
    int idx;

    if (!_ui_focusBank(&bank))
        return ch;
    idx = mem_bankIndex(true, bank, ch);
    if (idx >= 0)
        return (uint16_t)idx;
    _ui_setFocusBank(false, 0);
    return ch;
}

static int _ui_fsm_loadChannel(int16_t channel_index, bool *sync_rtx);

/*
 * The memory index of a side may name no channel: deleted since, or a
 * position past the end of the bank chosen since (a bank counts from
 * its first channel, all the channels from channel 1). Load the next
 * channel there is after it, or the first one.
 */
/* Positions there are: the bank's channels, or every channel. */
static uint16_t _ui_memCount(void)
{
    uint16_t sel;

    if (_ui_focusBank(&sel))
    {
        bankHdr_t bank = { 0 };

        if (mem_bankHeader(&bank, sel) == -1)
            return 0;
        return bank.ch_count;
    }
#ifdef UI_OWN_BANKS
    return MEM_CHANNELS;
#else
    return 1024;
#endif
}

static bool _ui_memLoadable(int32_t idx);

static bool _ui_memUsed(uint16_t pos, void *ctx)
{
    (void) ctx;
    return _ui_memLoadable(pos);
}

static int _ui_loadNearestChannel(uint16_t idx, bool *sync_rtx)
{
    int32_t at = mem_step(idx, +1, _ui_memCount(), _ui_memUsed, NULL);

    if (at < 0)
        return -1;
    return _ui_fsm_loadChannel((int16_t)at, sync_rtx);
}

/*
 * Up or down to the next channel there is on the focused side, over
 * empty slots, wrapping past the last one; in a bank, the bank's next.
 */
static void _ui_memStep(int dir, bool *sync_rtx)
{
    int32_t at = mem_step(_ui_focusMemIndex(), dir, _ui_memCount(),
                          _ui_memUsed, NULL);

    if (at >= 0)
        _ui_fsm_loadChannel((int16_t)at, sync_rtx);
}

/**
 * Put the VFO snapshot back on the edit-focus side.
 */
static void _ui_restoreFocusVfo(bool *sync_rtx)
{
    if (dual_watch_focus_channel() == &state.dw_channel)
    {
        state.dw_channel = state.dw_vfo_channel;
        state.dw_is_mem = false;
        nvm_writeDwChannelData(&state.dw_channel);
    }
    else
    {
        state.channel = state.vfo_channel;
        state.channel_is_mem = false;
        if (sync_rtx != NULL)
            *sync_rtx = true;
    }
}

static int _ui_fsm_loadChannel(int16_t channel_index, bool *sync_rtx)
{
    channel_t channel;
    int32_t selected_channel = channel_index;
    uint16_t sel;
    // If the side being edited uses a bank, get index from it
    if(_ui_focusBank(&sel))
    {
        bankHdr_t bank = { 0 };
        mem_bankHeader(&bank, sel);
        if((channel_index < 0) || (channel_index >= bank.ch_count))
            return -1;
        channel_index = mem_bankChannel(sel, channel_index);
    }

    int result = cps_readChannel(&channel, channel_index);
    // Read successful and channel is valid
    if((result != -1) && _ui_channel_valid(&channel))
    {
        channel_t *dst = &state.channel;

        /*
         * Dual watch: the memory goes on the side being edited, not
         * always on the silent RX side.
         */
        if (state.settings.dual_watch)
            dst = dual_watch_focus_channel();

        if (dst == &state.dw_channel)
        {
            if (!state.dw_is_mem)
                state.dw_vfo_channel = state.dw_channel;
            state.dw_channel_index = (uint16_t)selected_channel;
            state.dw_channel = channel;
            state.dw_is_mem = true;
            nvm_writeDwChannelData(&state.dw_channel);
        }
        else
        {
            if (!state.channel_is_mem)
                state.vfo_channel = state.channel;
            state.channel_index = (uint16_t)selected_channel;
            state.channel = channel;
            state.channel_is_mem = true;
            *sync_rtx = true;
        }
    }

    return result;
}

/* Load a channel of the channel list, by its number. */
static int _ui_loadListChannel(uint16_t ch, bool *sync_rtx)
{
    channel_t c;

    if (cps_readChannel(&c, ch) == -1 || !_ui_channel_valid(&c))
        return -1;
    return _ui_fsm_loadChannel((int16_t)_ui_focusIndexOf(ch), sync_rtx);
}

void _ui_textInputReset(char *buf, size_t bufSize);
static void _ui_textInputResume(char *buf);
static unsigned long _ui_parseU(const char *s, unsigned long maxv);
int _ui_dvMenuCount(void);
int _ui_dvMenuKind(uint8_t index);
int _ui_dvMenuIndex(int kind);
uint8_t _ui_dvRowMap(uint8_t page, uint8_t shown);
uint8_t _ui_dvRowUnmap(uint8_t page, uint8_t row);
int _ui_dvPageRows(uint8_t page);
void _ui_textInputKeypad(char *buf, uint16_t max_len, kbd_msg_t msg,
                                bool callsign);
void _ui_textInputDel(char *buf);
static void _ui_numInputDigit(char *buf, uint8_t maxlen, uint8_t digit);
static void _ui_menuUp(uint16_t menu_entries);
static void _ui_menuDown(uint16_t menu_entries);
void _ui_textInputConfirm(char *buf);

/*
 * Numeric fields (IDs, talkgroups, colour codes, DG-IDs, RAN, NAC): one
 * way to type them, everywhere. Up/Down step as before; a digit typed
 * replaces the value, the next ones are appended; a value past the
 * field's maximum is refused with a bubble ("Max ..."), the value kept;
 * Enter takes the value, or refuses one under the minimum ("Min ...");
 * Esc puts back the value the edit started with.
 */
enum { NUM_KEY_OTHER = 0, NUM_KEY_CHANGED, NUM_KEY_DONE, NUM_KEY_CANCEL };

/* A long Up/Down on a numeric field: this many at a time */
#define NUM_LONG_STEP 10

/*
 * Up/Down held on a numeric field or a VFO: the long press comes again
 * every KEY_REPEAT_MS until the key is let go or the screen changes.
 */
#define KEY_REPEAT_MS 250
/* A list held: one row at a time */
#define ROW_REPEAT_MS 100
static uint32_t  key_rep_msg = 0;
static uint32_t  key_rep_keys = 0;
static long long key_rep_tick = 0;
static uint8_t   key_rep_screen = 0;
static uint16_t  key_rep_ms = KEY_REPEAT_MS;
/* The key event being handled, 0 for the others */
static kbd_msg_t key_now;

static void _ui_keyRepeatArm(kbd_msg_t msg)
{
    if (!msg.long_press || (msg.keys != KEY_UP && msg.keys != KEY_DOWN))
        return;
    key_rep_msg = msg.value;
    key_rep_keys = msg.keys;
    key_rep_tick = getTick();
    key_rep_screen = state.ui_screen;
    key_rep_ms = KEY_REPEAT_MS;
}

/*
 * Up/Down held in a list: it goes on row by row, fast, until the key is
 * let go. @return true when the move is such a repeat, which stops at
 * the ends of the list instead of wrapping.
 */
static bool _ui_rowRepeat(void)
{
    if (!key_now.long_press ||
        (key_now.keys != KEY_UP && key_now.keys != KEY_DOWN))
        return false;
    _ui_keyRepeatArm(key_now);
    key_rep_ms = ROW_REPEAT_MS;
    return true;
}

/* One row up or down (dir -1 or 1) in a list of n rows. */
static uint16_t _ui_rowStep(uint16_t row, uint16_t n, int dir)
{
    bool held = _ui_rowRepeat();

    if (n == 0)
        return 0;
    if (dir < 0)
        return (row > 0) ? row - 1 : (held ? 0 : (uint16_t)(n - 1));
    return (row + 1 < n) ? row + 1 : (held ? (uint16_t)(n - 1) : 0);
}

/* A long press that is not Up or Down: the lists ignore it. */
static bool _ui_otherLongPress(kbd_msg_t msg)
{
    return msg.long_press && msg.keys != KEY_UP && msg.keys != KEY_DOWN;
}

static numEdit_t num_edit;

static char      num_bubble[24];
static long long num_bubble_end;
#define NUM_BUBBLE_MS 1500

static void _ui_numEditBegin(uint32_t v)
{
    numEdit_begin(&num_edit, v);
}

static void _ui_numBubble(const char *what, uint32_t v, uint8_t base)
{
    if (base == 16)
        sniprintf(num_bubble, sizeof(num_bubble), "%s %03lX", what,
                  (unsigned long) v);
    else
        sniprintf(num_bubble, sizeof(num_bubble), "%s %lu", what,
                  (unsigned long) v);
    num_bubble_end = getTick() + NUM_BUBBLE_MS;
}

/**
 * \brief One key of a numeric field being edited.
 *
 * @param msg: the key.
 * @param v: the value shown, updated by a digit or by Esc.
 * @param min, max: the field's bounds.
 * @param base: 10, or 16 (digits 0 to 9 typed, A to F by Up/Down).
 * @return NUM_KEY_CHANGED (a digit, *v new), NUM_KEY_DONE (Enter, *v in
 * bounds), NUM_KEY_CANCEL (Esc, *v back to the start), or NUM_KEY_OTHER
 * (anything else: Up/Down, which the caller steps, start a new number).
 */
static int _ui_numEditKey(kbd_msg_t msg, uint32_t *v, uint32_t min,
                          uint32_t max, uint8_t base)
{
    if (msg.keys & KEY_ESC)
    {
        *v = numEdit_cancel(&num_edit);
        return NUM_KEY_CANCEL;
    }
    if (msg.keys & KEY_ENTER)
    {
        if (numEdit_enter(*v, min) != NUM_EDIT_OK)
        {
            _ui_numBubble("Min", min, base);
            return NUM_KEY_OTHER;
        }
        return NUM_KEY_DONE;
    }
    if (input_isNumberPressed(msg))
    {
        if (numEdit_digit(&num_edit, v, input_getPressedNumber(msg), max,
                          base) != NUM_EDIT_OK)
        {
            _ui_numBubble("Max", max, base);
            return NUM_KEY_OTHER;
        }
        return NUM_KEY_CHANGED;
    }
    /* Up/Down start a new number; a key let go changes nothing */
    if (msg.keys & (KEY_UP | KEY_DOWN | KNOB_LEFT | KNOB_RIGHT))
    {
        numEdit_stepped(&num_edit);
        _ui_keyRepeatArm(msg);
    }
    return NUM_KEY_OTHER;
}

/**
 * Snapshot the edit-focus VFO (A or B) for later restore from MEM.
 */
static void _ui_snapshotFocusToVfo(void)
{
    channel_t *fch = dual_watch_focus_channel();

    if (fch == &state.dw_channel)
    {
        if (!state.dw_is_mem)
            state.dw_vfo_channel = state.dw_channel;
    }
    else if (!state.channel_is_mem)
    {
        state.vfo_channel = state.channel;
    }
}

/**
 * Write frequencies into the edit-focus VFO and sync/persist as needed.
 */
static void _ui_setFocusFrequencies(freq_t rx, freq_t tx, bool *sync_rtx)
{
    channel_t *fch = dual_watch_focus_channel();

    fch->rx_frequency = rx;
    fch->tx_frequency = tx;
    if (fch == &state.channel)
    {
        if (sync_rtx != NULL)
            *sync_rtx = true;
    }
    else
    {
        nvm_writeDwChannelData(&state.dw_channel);
    }
}

/**
 * Keep NVM / RTX in sync after mutating the edit-focus channel in place.
 * On a memory channel the change lasts until a channel is loaded: the
 * saved one is only written by the channel editor.
 */
static void _ui_focusChannelChanged(channel_t *fch, bool *sync_rtx)
{
    if (fch == &state.channel)
    {
        if (sync_rtx != NULL)
            *sync_rtx = true;
    }
    else if (fch == &state.dw_channel)
    {
        nvm_writeDwChannelData(&state.dw_channel);
    }
}

/* The row was chosen for the screen opening, even if it did not change. */
static bool menu_pos_set;

/* The close call capture to be saved in the channel picked in the list. */
static channel_t cc_channel;

/**
 * Start label editor after capturing VFO into a free slot (create flow).
 */
static void _ui_startCreateChannelFromVfo(uint16_t index)
{
    ui_state.save_channel_index = index;
    ui_state.creating_channel = true;
    /*
     * Always capture the edit-focus VFO (A/B), not the silent RX side.
     * In MEM mode fall back to the last VFO snapshot.
     */
    if (close_call_is_active())
        ui_state.edit_channel = cc_channel;
    else if (state.tuner_mode == VFO)
        ui_state.edit_channel = *dual_watch_focus_channel();
    else
        ui_state.edit_channel = state.vfo_channel;
#ifdef CONFIG_DVAUTO
    /* An Auto VFO saves the mode it heard, ready to answer. */
    dv_link_auto_apply(&ui_state.edit_channel);
#endif
#ifdef UI_OWN_BANKS
    /* What was captured is a frequency, not a bank to follow. */
    roam_chan_set(&ui_state.edit_channel, SCAN_BANK_MAX);
#endif

    _ui_textInputReset(ui_state.new_channel_name,
                       sizeof(ui_state.new_channel_name));
    state.ui_screen = MENU_CHANNEL_SAVE;
}

/**
 * Open the full channel editor for an occupied slot.
 */
static void _ui_startEditChannel(uint16_t index)
{
    channel_t ch;
    if (cps_readChannel(&ch, index) != 0)
        return;

    ui_state.save_channel_index = index;
    ui_state.edit_channel = ch;
    ui_state.creating_channel = false;
    ui_state.menu_selected = 0;
    ui_state.edit_mode = false;
    /* Banks and Skip scan are kept apart: edited on copies too. */
    ui_bnk.ce_mask = scan_banks_of(&state.scan_banks, index);
    ui_bnk.ce_skip = scan_skip(&state.scan_banks, index);
    state.ui_screen = MENU_CHANNEL_EDIT;
}

/* Labels typed on the radio. The codeplug slot stays CPS_STR_SIZE. */
#define CH_LABEL_MAX 16

/**
 * Commit the edited name into the selected channel slot.
 */
static int _ui_commitSaveChannel(void)
{
    channel_t ch = ui_state.creating_channel ? ui_state.edit_channel
                                             : state.channel;
    _ui_textInputConfirm(ui_state.new_channel_name);
    memset(ch.name, 0, sizeof(ch.name));
    strncpy(ch.name, ui_state.new_channel_name, CH_LABEL_MAX);
#ifdef CONFIG_DVAUTO
    dv_link_auto_apply(&ch);
#endif

#ifdef CONFIG_TETRA
    if (ch.mode == OPMODE_TETRA && ch.tetra.listen_all == 0 &&
        ch.tetra.list_index == 0)
    {
        /* Default new TETRA channels to listen-all until a list is set. */
        ch.tetra.listen_all = 1;
    }
#endif

    int result = cps_writeChannel(ch, ui_state.save_channel_index);
    if (result == 0)
    {
        channel_t *fch = dual_watch_focus_channel();

        if (fch == &state.dw_channel)
        {
            if (!state.dw_is_mem)
                state.dw_vfo_channel = state.dw_channel;
            state.dw_channel = ch;
            state.dw_is_mem = true;
            state.dw_channel_index =
                _ui_focusIndexOf(ui_state.save_channel_index);
        }
        else
        {
            if (!state.channel_is_mem)
                state.vfo_channel = state.channel;
            state.channel = ch;
            state.channel_is_mem = true;
            state.channel_index =
                _ui_focusIndexOf(ui_state.save_channel_index);
        }
        _ui_focusChannelChanged(fch, NULL);
        ui_state.creating_channel = false;
        state.ui_screen  = MAIN_MEM;
        state.tuner_mode = CH;
    }
    return result;
}


static uint16_t _ui_listCount(uint8_t screen);

/*
 * Row of the channel list after deleting the channel of row idx: the
 * next one, or the one before when it was the last. The C62 keeps its
 * slots in place; elsewhere the list closes up, so the next channel takes
 * row idx.
 */
static uint16_t _ui_rowAfterDelete(uint16_t idx)
{
    uint16_t n = _ui_listCount(MENU_CHANNEL);

#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    if (idx + 1 < n)
        return (uint16_t)(idx + 1);
    return (uint16_t)((idx > 0) ? idx - 1 : 0);
#else
    if (idx < n)
        return idx;
#endif
    return (uint16_t)((n > 0) ? n - 1 : 0);
}

/* Where the delete prompt goes back to (the channel list). */
static uint8_t delete_return = MENU_CHANNEL;

static void _ui_startDeleteChannel(uint16_t index)
{
    ui_state.save_channel_index = index;
    delete_return = state.ui_screen;
    state.ui_screen = MENU_CHANNEL_DELETE;
}

/**
 * Copy a saved channel onto a VFO that is already showing that slot.
 * The other VFO is left as it is.
 */
static void _ui_refreshShownChannel(const channel_t *ch, uint16_t index,
                                    bool *sync_rtx)
{
    /* A side in a bank holds the rank of its channel */
    int rx_index = mem_bankIndex(state.bank_enabled, state.bank, index);
    int dw_index = mem_bankIndex(state.dw_bank_enabled, state.dw_bank, index);
    bool on_rx = state.channel_is_mem && state.channel_index == rx_index;
    bool on_dw = state.settings.dual_watch && state.dw_is_mem &&
                 state.dw_channel_index == dw_index;

    /*
     * Memory screen without dual watch: the slot on screen is
     * channel_index, even if the mem flag was not set.
     */
    if (!state.settings.dual_watch &&
        ui_state.last_main_state == MAIN_MEM &&
        state.channel_index == rx_index)
        on_rx = true;

    if (on_rx)
    {
        state.channel = *ch;
        state.channel_is_mem = true;
        if (sync_rtx != NULL)
            *sync_rtx = true;
    }
    if (on_dw)
    {
        state.dw_channel = *ch;
        state.dw_is_mem = true;
        nvm_writeDwChannelData(&state.dw_channel);
    }
}

static void _ui_notice(const char *text);

#ifdef UI_OWN_BANKS
/*
 * The banks change: a side that uses one keeps its bank and its channel,
 * though the bank's row in the table and the channel's rank may move.
 * Index 0 is state.channel's side, 1 state.dw_channel's.
 */
typedef struct
{
    uint8_t slot;       /* the bank's place in the table */
    int     ch;         /* the channel's number, -1 for none */
}
bankKeep_t;

static void _ui_banksKeep(bankKeep_t keep[2])
{
    for (int i = 0; i < 2; i++)
    {
        bool     en   = i ? state.dw_bank_enabled : state.bank_enabled;
        uint16_t bank = i ? state.dw_bank : state.bank;
        uint16_t idx  = i ? state.dw_channel_index : state.channel_index;

        keep[i].slot = en ? scan_banks_slot_at(&state.scan_banks,
                                               (uint8_t)bank)
                          : SCAN_BANK_MAX;
        keep[i].ch = en ? mem_bankChannel(bank, idx) : (int)idx;
    }
}

static void _ui_banksBack(const bankKeep_t keep[2])
{
    for (int i = 0; i < 2; i++)
    {
        bool     *en   = i ? &state.dw_bank_enabled : &state.bank_enabled;
        uint16_t *bank = i ? &state.dw_bank : &state.bank;
        uint16_t *idx  = i ? &state.dw_channel_index : &state.channel_index;
        int       at   = -1;
        bool      mem  = i ? state.dw_is_mem : state.channel_is_mem;
        bool      used = keep[i].slot < SCAN_BANK_MAX &&
                         state.scan_banks.b[keep[i].slot].used;

        if (!*en)
            continue;
        if (used)
        {
            *bank = scan_banks_row_of(&state.scan_banks, keep[i].slot);
            if (keep[i].ch >= 0)
                at = mem_bankIndex(true, *bank, (uint16_t)keep[i].ch);
        }
        /* The bank is gone, or its channel left it: all the channels */
        if (at < 0 && (mem || !used))
        {
            *en = false;
            *bank = 0;
            at = keep[i].ch;
        }
        *idx = (at >= 0) ? (uint16_t)at : 0;
    }
}
#endif

static int _ui_commitEditChannel(bool *sync_rtx)
{
    channel_t ch = ui_state.edit_channel;
#ifdef CONFIG_TETRA
    if (ch.mode == OPMODE_TETRA && ch.tetra.listen_all == 0 &&
        ch.tetra.list_index == 0)
        ch.tetra.listen_all = 1;
#endif
#ifdef UI_OWN_BANKS
    if (roam_chan_is(&ch) && !roam_first_site(&ch))
    {
        _ui_notice("No TETRA in bank");
        return -1;
    }
#endif
    int result = cps_writeChannel(ch, ui_state.save_channel_index);
    if (result == 0)
    {
#ifdef UI_OWN_BANKS
        bankKeep_t keep[2];

        _ui_banksKeep(keep);
        scan_banks_set_of(&state.scan_banks, ui_state.save_channel_index,
                          ui_bnk.ce_mask);
        _ui_banksBack(keep);
        scan_set_skip(&state.scan_banks, ui_state.save_channel_index,
                      ui_bnk.ce_skip);
        nvm_writeScanBanks(&state.scan_banks);
#endif
        _ui_refreshShownChannel(&ch, ui_state.save_channel_index, sync_rtx);
        state.ui_screen     = MENU_CHANNEL;
        ui_state.menu_selected = ui_state.save_channel_index;
        ui_state.edit_mode = false;
    }
    return result;
}

static void _ui_fsm_confirmVFOInput(bool *sync_rtx)
{
    vp_flush();
    // Switch to TX input
    if(ui_state.input_set == SET_RX)
    {
        ui_state.input_set = SET_TX;
        // Reset input position
        ui_state.input_position = 0;
        // announce the rx frequency just confirmed with Enter.
        vp_queueFrequency(ui_state.new_rx_frequency);
        // defer playing till the end.
        // indicate that the user has moved to the tx freq field.
        vp_announceInputReceiveOrTransmit(true, vpqDefault);
    }
    else if(ui_state.input_set == SET_TX)
    {
        // Save new frequency setting
        // If TX frequency was not set, TX = RX
        if(ui_state.new_tx_frequency == 0)
        {
            ui_state.new_tx_frequency = ui_state.new_rx_frequency;
        }
        // Apply new frequencies if they are valid (edit-focus VFO)
        if(_ui_freq_check_limits(ui_state.new_rx_frequency) &&
           _ui_freq_check_limits(ui_state.new_tx_frequency))
        {
            channel_t *fch;

            _ui_setFocusFrequencies(ui_state.new_rx_frequency,
                                    ui_state.new_tx_frequency, sync_rtx);
            fch = dual_watch_focus_channel();
            _ui_airband_entered(fch, fch->rx_frequency, true);
            _ui_focusChannelChanged(fch, sync_rtx);
            // force init to clear any prompts in progress.
            // defer play because play is called at the end of the function
            //due to above freq queuing.
            vp_announceFrequencies(ui_state.new_rx_frequency,
                                   ui_state.new_tx_frequency, vpqInit);
        }
        else
        {
            vp_announceError(vpqInit);
        }

        state.ui_screen = MAIN_VFO;
    }

    vp_play();
}

static void _ui_fsm_insertVFONumber(kbd_msg_t msg, bool *sync_rtx)
{
    // Advance input position
    ui_state.input_position += 1;
    // clear any prompts in progress.
    vp_flush();
    // Save pressed number to calculate frequency and show in GUI
    ui_state.input_number = input_getPressedNumber(msg);
    // queue the digit just pressed.
    vp_queueInteger(ui_state.input_number);
    /* Point after the MHz digits: 3 of 7, or 4 when extended RX. */
    if (ui_state.input_position == (uint8_t)(_ui_freq_digits() - 4))
        vp_queuePrompt(PROMPT_POINT);

    if(ui_state.input_set == SET_RX)
    {
        if(ui_state.input_position == 1)
            ui_state.new_rx_frequency = 0;
        // Calculate portion of the new RX frequency
        ui_state.new_rx_frequency = _ui_freq_add_digit(ui_state.new_rx_frequency,
                                                       ui_state.input_position,
                                                       ui_state.input_number);
        if (ui_state.input_position
            >= _ui_freq_digits()) { // queue the rx freq just completed.
            vp_queueFrequency(ui_state.new_rx_frequency);
            /// now queue tx as user has changed fields.
            vp_queuePrompt(PROMPT_TRANSMIT);
            // Switch to TX input
            ui_state.input_set = SET_TX;
            // Reset input position
            ui_state.input_position = 0;
            // Reset TX frequency
            ui_state.new_tx_frequency = 0;
        }
    }
    else if(ui_state.input_set == SET_TX)
    {
        if(ui_state.input_position == 1)
            ui_state.new_tx_frequency = 0;
        // Calculate portion of the new TX frequency
        ui_state.new_tx_frequency = _ui_freq_add_digit(ui_state.new_tx_frequency,
                                                       ui_state.input_position,
                                                       ui_state.input_number);
        if (ui_state.input_position >= _ui_freq_digits()) {
            // Save both inserted frequencies
            if(_ui_freq_check_limits(ui_state.new_rx_frequency) &&
               _ui_freq_check_limits(ui_state.new_tx_frequency))
            {
                channel_t *fch;

                _ui_setFocusFrequencies(ui_state.new_rx_frequency,
                                        ui_state.new_tx_frequency, sync_rtx);
                fch = dual_watch_focus_channel();
                _ui_airband_entered(fch, fch->rx_frequency, true);
                _ui_focusChannelChanged(fch, sync_rtx);
                // play is called at end.
                vp_announceFrequencies(ui_state.new_rx_frequency,
                                       ui_state.new_tx_frequency, vpqInit);
            }

            state.ui_screen = MAIN_VFO;
        }
    }

    vp_play();
}

#ifdef CONFIG_SCREEN_BRIGHTNESS
static void _ui_changeBrightness(int variation)
{
    state.settings.brightness += variation;

    // Max value for brightness is 100, min value is set to 5 to avoid complete
    //  display shutdown.
    if(state.settings.brightness > 100) state.settings.brightness = 100;
    if(state.settings.brightness < 5)   state.settings.brightness = 5;

    display_setBacklightLevel(state.settings.brightness);
}
#endif

#ifdef CONFIG_SCREEN_CONTRAST
static void _ui_changeContrast(int variation)
{
    if(variation >= 0)
        state.settings.contrast =
        (255 - state.settings.contrast < variation) ? 255 : state.settings.contrast + variation;
    else
        state.settings.contrast =
        (state.settings.contrast < -variation) ? 0 : state.settings.contrast + variation;

    display_setContrast(state.settings.contrast);
}
#endif

static void _ui_changeTimer(int variation)
{
    if ((state.settings.display_timer == TIMER_OFF && variation < 0) ||
        (state.settings.display_timer == TIMER_1H && variation > 0))
    {
        return;
    }

    state.settings.display_timer += variation;
}

static void _ui_changeKbdTimer(int variation)
{
    if ((state.settings.kbd_timer == TIMER_OFF && variation < 0) ||
        (state.settings.kbd_timer == TIMER_1H && variation > 0))
    {
        return;
    }

    state.settings.kbd_timer += variation;
    if (state.settings.kbd_timer == TIMER_OFF) {
        kbd_lit = true;
        last_key_tick = getTick();
        platform_setKeyboardBacklight(true);
    }
}

static void _ui_changeMacroLatch(bool newVal)
{
    state.settings.macroMenuLatch = newVal ? 1 : 0;
    vp_announceSettingsOnOffToggle(&currentLanguage->macroLatching,
                                   vp_getVoiceLevelQueueFlags(),
                                   state.settings.macroMenuLatch);
}

#ifdef CONFIG_M17
static void _ui_changeM17Can(int variation, bool *sync_rtx)
{
    channel_t *fch = dual_watch_focus_channel();
    uint8_t can;

    /* CAN is stored on the M17 channel, not in the global settings. */
    if (fch->mode != OPMODE_M17)
        return;

    can = fch->m17.txCan;
    if (variation < 0)
        can = (uint8_t)((can + 15) & 15);
    else
        can = (uint8_t)((can + 1) & 15);
    fch->m17.txCan = can;
    fch->m17.rxCan = can;
    _ui_focusChannelChanged(fch, sync_rtx);
}
#endif

static void _ui_changeVoiceLevel(int variation)
{
    if ((state.settings.vpLevel == vpNone && variation < 0) ||
        (state.settings.vpLevel == vpHigh && variation > 0))
        {
            return;
        }

    state.settings.vpLevel += variation;

    // Force these flags to ensure the changes are spoken for levels 1 through 3.
    enum vpQueueFlags flags = vpqInit
                         | vpqAddSeparatingSilence
                         | vpqPlayImmediately;

    if (!vp_isPlaying())
    {
        flags |= vpqIncludeDescriptions;
    }

    vp_announceSettingsVoiceLevel(flags);
}

static void _ui_changePhoneticSpell(bool newVal)
{
    state.settings.vpPhoneticSpell = newVal ? 1 : 0;

    vp_announceSettingsOnOffToggle(&currentLanguage->phonetic,
                                   vp_getVoiceLevelQueueFlags(),
                                   state.settings.vpPhoneticSpell);
}

static bool _ui_timerElapsed(uint8_t timer, long long elapsed)
{
    switch (timer)
    {
        case TIMER_OFF:
            return false;
        case TIMER_5S:
        case TIMER_10S:
        case TIMER_15S:
        case TIMER_20S:
        case TIMER_25S:
        case TIMER_30S:
            return elapsed >= (5000 * timer);
        case TIMER_1M:
        case TIMER_2M:
        case TIMER_3M:
        case TIMER_4M:
        case TIMER_5M:
            return elapsed >= (60000 * (timer - (TIMER_1M - 1)));
        case TIMER_15M:
        case TIMER_30M:
        case TIMER_45M:
            return elapsed >=
                (60000 * 15 * (timer - (TIMER_15M - 1)));
        case TIMER_1H:
            return elapsed >= 60 * 60 * 1000;
    }

    return false;
}

bool _ui_checkStandby(long long time_since_last_event)
{
    if (standby)
        return false;

    return _ui_timerElapsed(state.settings.display_timer,
                            time_since_last_event);
}

static bool _ui_rxWake(void)
{
    rtxStatus_t st = *rtx_getStatus();

#ifdef CONFIG_M17
    if (st.opMode == OPMODE_M17 || rtx_autoM17())
        return st.lsfOk && (st.opStatus == RX) && st.M17_clear;
#endif
#ifdef CONFIG_TETRA
    if (st.opMode == OPMODE_TETRA)
    {
        struct tetraStatus ts;
        tetra_getStatus(&ts);
        return ts.voice && !ts.callEncrypted;
    }
#endif
    return rtx_rxSquelchOpen();
}

static void _ui_setKbdLight(bool on)
{
    if (kbd_lit == on)
        return;

    kbd_lit = on;
    platform_setKeyboardBacklight(on);
}

static void _ui_enterStandby()
{
    if(standby)
        return;

    standby = true;
    redraw_needed = false;
    display_setBacklightLevel(0);
}

/**
 * A TETRA text message that has just come in wakes the display up. The
 * calls are those of _ui_rxWake(): clear voice only.
 */
static bool _ui_tetraNewText(void)
{
#ifdef CONFIG_TETRA
    static long long lastSds;
    struct tetraStatus ts;
    bool newSds;

    if (state.channel.mode != OPMODE_TETRA)
        return false;

    tetra_getStatus(&ts);
    newSds = (ts.sdsSrc != 0) && (ts.sdsTime != lastSds);
    lastSds = ts.sdsTime;

    return newSds;
#else
    return false;
#endif
}

static bool _ui_exitStandby(long long now)
{
    last_event_tick = now;

    if(!standby)
        return false;

    standby = false;
    redraw_needed = true;
    display_setBacklightLevel(state.settings.brightness);

    return true;
}

/* The tones of an FM channel, spoken: CTCSS, or the DCS codes spelled */
static void _ui_announceTone(const channel_t *ch, enum vpQueueFlags flags)
{
    char text[24], rx[8], tx[8];

    if (fm_tone_type(&ch->fm, false) < FM_TONE_DCS_N &&
        fm_tone_type(&ch->fm, true) < FM_TONE_DCS_N)
    {
        vp_announceCTCSS(ch->fm.rxToneEn, ch->fm.rxTone, ch->fm.txToneEn,
                         ch->fm.txTone, flags);
        return;
    }
    fm_tone_text(rx, sizeof(rx), &ch->fm, false);
    fm_tone_text(tx, sizeof(tx), &ch->fm, true);
    sniprintf(text, sizeof(text), "R %s T %s", rx, tx);
    vp_announceText(text, flags);
}

static void _ui_dvApplyText(ui_state_t *ui)
{
    char *dst = NULL;
    int n = 8;

    channel_t *ch = dual_watch_focus_channel();

    _ui_textInputConfirm(ui->new_callsign);
    if (ui->dv_page == 1)
    {
        if (ui->menu_selected == 0)
            dst = ch->dstar_ur;
        else if (ui->menu_selected == 1)
            dst = ch->dstar_rpt1;
        else
            dst = ch->dstar_rpt2;
        n = 8;
    }
    else if (ui->dv_page == 3)
    {
        unsigned long id = _ui_parseU(ui->new_callsign, 16777215ul);
        ch->dpmr_called = (uint32_t) id;
        return;
    }
    else if (ui->dv_page == 4 && ui->menu_selected == 2)
    {
        dst = ch->ysf_dest;
        n = 10;
    }
    if (dst == NULL)
        return;
    /*
     * Copy the text only, space padded. A plain memcpy of n bytes
     * also stored the terminator and old buffer bytes after it: the
     * list (which stops at the NUL) then hid the module letter.
     */
    memset(dst, ' ', (size_t) n);
    for (int i = 0; i < n && ui->new_callsign[i] != '\0' &&
                    ui->new_callsign[i] != '_'; i++)
        dst[i] = ui->new_callsign[i];
}

/* Next or previous identity of a channel: default, then each in use. */
static void _ui_identityStep(channel_t *ch, int dir)
{
    int v = (ch->identity <= IDENTITY_MAX) ? ch->identity : 0;

    for (int i = 0; i <= IDENTITY_MAX; i++)
    {
        v = (v + (dir > 0 ? 1 : IDENTITY_MAX)) % (IDENTITY_MAX + 1);
        if (v == 0 || state.identities.ids[v - 1].used)
            break;
    }
    ch->identity = (uint8_t) v;
}


/*
 * Bounds of the numeric fields, from the protocols:
 * - C4FM DG-ID: 00 to 99 (Yaesu DG-ID function);
 * - NXDN RAN: 6 bits, 0 to 63; unit and group IDs: 16 bits, 1 to 65519
 *   for stations, 65520 to 65535 kept for special calls (65535: all),
 *   so the called ID goes to 65535;
 * - P25 NAC 12 bits ($000 to $FFF), talkgroup 16 bits (1 to 65535,
 *   $FFFF all), unit ID 24 bits;
 * - DMR colour code 0 to 15, IDs and talkgroups 24 bits;
 * - dPMR IDs 24 bits; M17 CAN 0 to 15; TETRA ISSI/GSSI 24 bits.
 */
#define YSF_DGID_MAX 99
#define NXDN_ID_MAX  65535
#define NXDN_UNIT_MAX 65519
#define DPMR_ID_MAX  16777215u
#define P25_TG_MAX   65535u

/* A DG-ID stepped: one step wraps round, a long one stops at the ends */
static uint8_t _ui_dgidStep(uint8_t g, int dir)
{
    int v = (int) g + dir;

    if (g > YSF_DGID_MAX)
        v = (dir > 0) ? 0 : YSF_DGID_MAX;
    else if (v < 0)
        v = (dir == -1) ? YSF_DGID_MAX : 0;
    else if (v > YSF_DGID_MAX)
        v = (dir == 1) ? 0 : YSF_DGID_MAX;
    return (uint8_t) v;
}

static bool _ui_dvTextField(const ui_state_t *ui)
{
    /* dPMR row 0 is the identity, picked with Up/Down. */
    if (ui->dv_page == 1 || (ui->dv_page == 3 && ui->menu_selected == 1))
        return true;
    return ui->dv_page == 4 && ui->menu_selected == 2;
}

static void _ui_dvStepNumber(ui_state_t *ui, int dir, bool *sync_rtx)
{
    channel_t *ch = dual_watch_focus_channel();
    int v;

    if (dir == 0)
        return;
    if (ui->dv_page == 2 && ui->menu_selected == 0)
    {
        /* One step wraps round, a long one stops at the ends */
        v = (int) ch->nxdn_ran + dir;
        if (v < 0)
            v = (dir == -1) ? 63 : 0;
        if (v > 63)
            v = (dir == 1) ? 0 : 63;
        ch->nxdn_ran = (uint8_t) v;
    }
    else if ((ui->dv_page == 2 && ui->menu_selected == 1) ||
             (ui->dv_page == 3 && ui->menu_selected == 0))
    {
        /* NXDN source and dPMR own ID: those of the chosen identity. */
        _ui_identityStep(ch, dir);
    }
    else if (ui->dv_page == 2 && ui->menu_selected == 2)
    {
        v = (int) ch->nxdn_dst + dir;
        if (v < 0)
            v = 0;
        if (v > NXDN_ID_MAX)
            v = NXDN_ID_MAX;
        ch->nxdn_dst = (uint16_t) v;
    }
    else if (ui->dv_page == 4 && ui->menu_selected < 2)
    {
        uint8_t g = ui->menu_selected ? ch->ysf_tx_dgid : ch->ysf_rx_dgid;

        g = _ui_dgidStep(g, dir);
        if (ui->menu_selected)
            ch->ysf_tx_dgid = g;
        else
            ch->ysf_rx_dgid = g;
    }
    else if (ui->dv_page == 4 && ui->menu_selected == 3)
        ch->ysf_narrow = ch->ysf_narrow ? 0 : 1;
    else if (ui->dv_page == 4 && ui->menu_selected == 4)
        ch->ysf_dt = ysf_dt_step(ch->ysf_dt, dir);
    _ui_focusChannelChanged(ch, sync_rtx);
}

/*
 * The numeric rows of the digital pages: NXDN RAN (0 to 63) and called
 * ID (0 to 65535), C4FM DG-ID RX and TX (0 to 99). The own IDs are the
 * identity's, picked with Up/Down.
 */
static bool _ui_dvNumField(const ui_state_t *ui, uint32_t *v, uint32_t *min,
                           uint32_t *max)
{
    const channel_t *ch = dual_watch_focus_channel();

    *min = 0;
    if (ui->dv_page == 2 && ui->menu_selected == 0)
    {
        *v = ch->nxdn_ran;
        *max = 63;
    }
    else if (ui->dv_page == 2 && ui->menu_selected == 2)
    {
        *v = ch->nxdn_dst;
        *max = NXDN_ID_MAX;
    }
    else if (ui->dv_page == 4 && ui->menu_selected < 2)
    {
        *v = ui->menu_selected ? ch->ysf_tx_dgid : ch->ysf_rx_dgid;
        *max = YSF_DGID_MAX;
    }
    else
        return false;
    return true;
}

static void _ui_dvSetNum(const ui_state_t *ui, uint32_t v, bool *sync_rtx)
{
    channel_t *ch = dual_watch_focus_channel();

    if (ui->dv_page == 2 && ui->menu_selected == 0)
        ch->nxdn_ran = (uint8_t) v;
    else if (ui->dv_page == 2 && ui->menu_selected == 2)
        ch->nxdn_dst = (uint16_t) v;
    else if (ui->dv_page == 4 && ui->menu_selected == 0)
        ch->ysf_rx_dgid = (uint8_t) v;
    else if (ui->dv_page == 4 && ui->menu_selected == 1)
        ch->ysf_tx_dgid = (uint8_t) v;
    else
        return;
    _ui_focusChannelChanged(ch, sync_rtx);
}

static void _ui_dvPageKeys(kbd_msg_t msg, bool *sync_rtx)
{
    int rows = _ui_dvPageRows(ui_state.dv_page);
    int dir = 0;

    if (ui_state.edit_mode && _ui_dvTextField(&ui_state))
    {
        if (msg.keys & KEY_ENTER)
        {
            _ui_dvApplyText(&ui_state);
            {
                channel_t *ch = dual_watch_focus_channel();
                _ui_focusChannelChanged(ch, sync_rtx);
            }
            ui_state.edit_mode = false;
        }
        else if (msg.keys & KEY_ESC)
            ui_state.edit_mode = false;
        else if (msg.keys & KEY_F2 || msg.keys & KEY_UP ||
                 msg.keys & KEY_DOWN || msg.keys & KEY_LEFT ||
                 msg.keys & KEY_RIGHT)
            _ui_textInputDel(ui_state.new_callsign);
        else if (input_isCharPressed(msg))
            _ui_textInputKeypad(ui_state.new_callsign, 9, msg, true);
        return;
    }

    if (ui_state.edit_mode)
    {
        uint32_t nv, nmin, nmax;

        if (_ui_dvNumField(&ui_state, &nv, &nmin, &nmax))
        {
            int r = _ui_numEditKey(msg, &nv, nmin, nmax, 10);

            if (r == NUM_KEY_CHANGED || r == NUM_KEY_CANCEL)
                _ui_dvSetNum(&ui_state, nv, sync_rtx);
            if (r == NUM_KEY_DONE || r == NUM_KEY_CANCEL)
                ui_state.edit_mode = false;
            if (r != NUM_KEY_OTHER)
                return;
        }
        if (msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
            dir = 1;
        else if (msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)
            dir = -1;
        else if (msg.keys & KEY_ENTER || msg.keys & KEY_ESC)
            ui_state.edit_mode = false;
        /* Long press on a number: by 10 (repeated while held) */
        {
            uint32_t nv, nmin, nmax;

            if (dir != 0 && msg.long_press &&
                _ui_dvNumField(&ui_state, &nv, &nmin, &nmax))
                dir *= NUM_LONG_STEP;
        }
        if (dir != 0)
            _ui_dvStepNumber(&ui_state, dir, sync_rtx);
        return;
    }

    if (msg.keys & (KEY_UP | KNOB_LEFT | KEY_DOWN | KNOB_RIGHT))
    {
        /* Through the rows shown (the own IDs are the identity's). */
        uint8_t shown = _ui_dvRowUnmap(ui_state.dv_page,
                                       ui_state.menu_selected);

        if (msg.keys & (KEY_UP | KNOB_LEFT))
            shown = (uint8_t) ((shown + rows - 1) % rows);
        else
            shown = (uint8_t) ((shown + 1) % rows);
        ui_state.menu_selected = _ui_dvRowMap(ui_state.dv_page, shown);
    }
    else if (msg.keys & KEY_ENTER)
    {
        uint32_t nv, nmin, nmax;

        ui_state.edit_mode = true;
        if (_ui_dvNumField(&ui_state, &nv, &nmin, &nmax))
            _ui_numEditBegin(nv);
        if (_ui_dvTextField(&ui_state))
        {
            channel_t *ch = dual_watch_focus_channel();
            const char *src = ch->dstar_ur;
            if (ui_state.dv_page == 1 && ui_state.menu_selected == 1)
                src = ch->dstar_rpt1;
            else if (ui_state.dv_page == 1 && ui_state.menu_selected == 2)
                src = ch->dstar_rpt2;
            else if (ui_state.dv_page == 4)
                src = ch->ysf_dest;
            _ui_textInputReset(ui_state.new_callsign,
                               sizeof(ui_state.new_callsign));
            if (ui_state.dv_page == 3)
                sniprintf(ui_state.new_callsign,
                          sizeof(ui_state.new_callsign), "%lu",
                          (unsigned long) ch->dpmr_called);
            else
            {
                /*
                 * D-STAR fields are 8 characters, not terminated:
                 * reading 10 took the first letters of the next
                 * field (RPT1 "F4ALT  B" came back as "...BF4").
                 * A stray NUL ends the text, as in the list.
                 */
                size_t n = (ui_state.dv_page == 4)
                               ? sizeof(ui_state.new_callsign) - 1
                               : 8;
                size_t i;
                bool end = false;

                /* As the list shows it: nothing after a NUL. */
                for (i = 0; i < n; i++)
                {
                    if (src[i] == '\0')
                        end = true;
                    ui_state.new_callsign[i] =
                        (end || src[i] < ' ' || src[i] > '~') ? ' '
                                                               : src[i];
                }
                ui_state.new_callsign[n] = '\0';
            }
            _ui_textInputResume(ui_state.new_callsign);
        }
    }
    else if (msg.keys & KEY_ESC)
    {
        {
            int kind = DV_KIND_DSTAR;
            if (ui_state.dv_page == 2)
                kind = DV_KIND_NXDN;
            else if (ui_state.dv_page == 3)
                kind = DV_KIND_DPMR;
            else if (ui_state.dv_page == 4)
                kind = DV_KIND_YSF;
            ui_state.menu_selected = (uint8_t) _ui_dvMenuIndex(kind);
        }
        state.ui_screen = SETTINGS_DIGITAL;
    }
    (void) sync_rtx;
}

static void _ui_toggleLock(void);
static void _ui_copyVfo(bool *sync_rtx);

#ifdef CONFIG_DMR
/**
 * Settings > Digital > DMR, colour code or talkgroup of the channel in
 * use (a VFO's too): digits typed, Up/Down by one (the talkgroup through
 * the contacts), Enter or Esc ends.
 */
static void _ui_dmrSettingsEdit(kbd_msg_t msg, bool *sync_rtx)
{
    channel_t *ch = dual_watch_focus_channel();
    bool cc = ui_state.menu_selected == DMR_S_CC;
    uint32_t v = cc ? (uint32_t) (_ui_dmrFlags(ch) & 15u)
                    : (uint32_t) (ch->dpmr_called & DMR_ID_MAX);
    int dir = 0;
    int r;

    if (ch->mode != OPMODE_DMR)
    {
        ui_state.edit_mode = false;
        return;
    }
    r = _ui_numEditKey(msg, &v, cc ? 0 : 1, cc ? 15 : DMR_ID_MAX, 10);
    if (r == NUM_KEY_CHANGED || r == NUM_KEY_CANCEL)
    {
        if (cc)
            ch->nxdn_96 = (uint8_t) ((_ui_dmrFlags(ch) & 0xF0u) | v);
        else
            ch->dpmr_called = v;
        _ui_focusChannelChanged(ch, sync_rtx);
    }
    if (r == NUM_KEY_DONE || r == NUM_KEY_CANCEL)
        ui_state.edit_mode = false;
    if (r != NUM_KEY_OTHER)
        return;
    if (msg.keys & (KEY_UP | KNOB_RIGHT))
        dir = 1;
    else if (msg.keys & (KEY_DOWN | KNOB_LEFT))
        dir = -1;
    if (dir == 0)
        return;
    if (cc)
    {
        uint8_t f = _ui_dmrFlags(ch);

        ch->nxdn_96 = (uint8_t) ((f & 0xF0u) | ((f + 16 + dir) & 15u));
    }
    else
        _ui_dmrStepTg(ch, dir);
    _ui_focusChannelChanged(ch, sync_rtx);
}
#endif

#ifdef CONFIG_P25_RX
/**
 * Settings > Digital > P25, NAC or talkgroup of the channel in use (a
 * VFO's too). The NAC: hexadecimal digits typed (0 to 9; A to F with
 * Up/Down), 000 for any NAC (transmitting $293). The talkgroup:
 * decimal, 1 to 65535. Enter takes the value, Esc puts the old one
 * back.
 */
static void _ui_p25SettingsEdit(kbd_msg_t msg, bool *sync_rtx)
{
    channel_t *ch = dual_watch_focus_channel();
    bool nac = ui_state.menu_selected == P25_S_NAC;
    uint32_t v = nac ? ((ch->nxdn_src <= 0xFFFu) ? ch->nxdn_src : 0)
                     : (ch->dpmr_called & 0xFFFFu);
    int dir = 0;
    int r;

    if (ch->mode != OPMODE_P25)
    {
        ui_state.edit_mode = false;
        return;
    }
    r = _ui_numEditKey(msg, &v, nac ? 0 : 1, nac ? 0xFFFu : 65535u,
                       nac ? 16 : 10);
    if (r == NUM_KEY_DONE)
    {
        ui_state.edit_mode = false;
        return;
    }
    if (r == NUM_KEY_CANCEL)
        ui_state.edit_mode = false;
    else if (r == NUM_KEY_OTHER)
    {
        if (msg.keys & (KEY_UP | KNOB_RIGHT))
            dir = 1;
        else if (msg.keys & (KEY_DOWN | KNOB_LEFT))
            dir = -1;
        if (dir == 0)
            return;
        /* Long press: by 10, by $10 for the NAC (repeated while held) */
        if (msg.long_press)
            dir *= nac ? 16 : NUM_LONG_STEP;
        if (nac)
            v = (v + 0x1000u + (uint32_t) dir) & 0xFFFu;
        else
        {
            int32_t t = (int32_t) v + dir;

            v = (uint32_t) (t < 1 ? 1 : (t > 65535 ? 65535 : t));
        }
    }
    if (nac)
        ch->nxdn_src = (uint16_t) v;
    else
        ch->dpmr_called = v;
    _ui_focusChannelChanged(ch, sync_rtx);
}
#endif


static void _ui_quickNotice(const char *text);
extern const char *_ui_macroModeName(uint8_t mode);

/*
 * The value a quick menu key just set, in the notice bubble: the
 * operator sees what was chosen (a talkgroup and its contact name, a
 * RAN, a DG-ID, a tone...).
 */
static void _ui_quickValue(const channel_t *ch, uint8_t key)
{
    char t[28];

    t[0] = '\0';
    switch (ch->mode)
    {
#ifdef CONFIG_DMR
        case OPMODE_DMR:
        {
            bool priv = (ch->nxdn_96 & 0x90u) == 0x90u;

            if (key == 1)
                sniprintf(t, sizeof(t), "%s call", priv ? "Private"
                                                         : "Group");
            else if (key == 2 || key == 3)
            {
                uint32_t id = ch->dpmr_called & DMR_ID_MAX;
                const char *n = dmr_contact_name(state.dmr.contacts, id,
                                                 priv);

                sniprintf(t, sizeof(t), "%s %lu%s%s", priv ? "ID" : "TG",
                          (unsigned long)id, n != NULL ? " " : "",
                          n != NULL ? n : "");
            }
            else if (key == 4)
                sniprintf(t, sizeof(t), "Timeslot %u",
                          ((ch->nxdn_96 & 0xA0u) == 0xA0u) ? 1u : 2u);
            break;
        }
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
            if (key == 1)
            {
                if (ch->nxdn_src != 0 && ch->nxdn_src <= 0xFFFu)
                    sniprintf(t, sizeof(t), "NAC %03X",
                              (unsigned) ch->nxdn_src);
                else
                    sniprintf(t, sizeof(t), "NAC any, TX 293");
            }
            else if (key == 2 || key == 3)
                sniprintf(t, sizeof(t), "TG %lu",
                          (unsigned long) (ch->dpmr_called & 0xFFFFu));
            break;
#endif
#ifdef CONFIG_NXDN
        case OPMODE_NXDN:
            if (key == 1)
                sniprintf(t, sizeof(t), "RAN %u", ch->nxdn_ran);
            else if (key == 2 || key == 3)
                sniprintf(t, sizeof(t), "TG %u", ch->nxdn_dst);
            else if (key == 4)
                sniprintf(t, sizeof(t), "%s",
                          (ch->nxdn_96 & 0x40u) ? "12.5 kHz" : "6.25 kHz");
            break;
#endif
#ifdef CONFIG_DPMR
        case OPMODE_DPMR:
            if (key == 2 || key == 3)
                sniprintf(t, sizeof(t), "ID %lu",
                          (unsigned long)ch->dpmr_called);
            break;
#endif
#ifdef CONFIG_YSF
        case OPMODE_YSF:
        {
            static const char *dt[] = { "V/D1", "DN", "DN", "VW" };

            if (key == 1)
                sniprintf(t, sizeof(t), "%s",
                          dt[ysf_dt_usable(ch->ysf_dt)]);
            else if (key == 2 || key == 3)
                sniprintf(t, sizeof(t), "DG-ID %u", ch->ysf_tx_dgid);
            else if (key == 4)
                sniprintf(t, sizeof(t), "%s",
                          ch->ysf_narrow ? "Narrow" : "Wide");
            break;
        }
#endif
        case OPMODE_FM:
        {
            bool side = fm_tone_mainSide(&ch->fm);
            bool rx = fm_tone_type(&ch->fm, false) != FM_TONE_OFF;
            bool tx = fm_tone_type(&ch->fm, true) != FM_TONE_OFF;
            const char *kind =
                fm_tone_type(&ch->fm, side) >= FM_TONE_DCS_N ? "DCS"
                                                             : "CTCSS";

            if (key == 1 && !rx && !tx)
                sniprintf(t, sizeof(t), "Tone off");
            else if (key == 1)
                sniprintf(t, sizeof(t), "%s %s", kind,
                          (rx && tx) ? "TX+RX" : tx ? "TX" : "RX");
            else if ((key == 2 || key == 3) && !rx && !tx)
            {
                uint16_t tone = ctcss_tone[fm_tone_index(&ch->fm, true)];

                sniprintf(t, sizeof(t), "CTCSS %u.%u", tone / 10,
                          tone % 10);
            }
            else if (key == 2 || key == 3)
            {
                char v[8];

                fm_tone_text(v, sizeof(v), &ch->fm, side);
                sniprintf(t, sizeof(t), "%s %s", kind, v);
            }
            else if (key == 4)
                sniprintf(t, sizeof(t), "BW %s kHz",
                          chanStep_bandwidthKhz(ch->bandwidth));
            break;
        }
        default:
            break;
    }
    if (key == 5)
        sniprintf(t, sizeof(t), "%s", _ui_macroModeName(ch->mode));
    else if (key == 6)
    {
        if ((ch->power % 1000) / 100 == 0)
            sniprintf(t, sizeof(t), "Power %uW",
                      (unsigned)(ch->power / 1000));
        else
            sniprintf(t, sizeof(t), "Power %u.%uW",
                      (unsigned)(ch->power / 1000),
                      (unsigned)((ch->power % 1000) / 100));
    }
#ifdef CONFIG_SCREEN_BRIGHTNESS
    else if (key == 7 || key == 8)
        sniprintf(t, sizeof(t), "Brightness %u",
                  (unsigned)state.settings.brightness);
#endif
    if (t[0] != '\0')
        _ui_quickNotice(t);
}

/* First channel of a plan never used: the calling or a common one */
static uint16_t _ui_planHome(uint8_t plan)
{
    if (plan_last[plan] != 0)
        return plan_last[plan];
    if (plan == CHPLAN_MARINE)
        return 16;
    if (plan == CHPLAN_CB)
        return 19;
    return chanPlan_first(plan);
}

/**
 * Put the VFO in focus in a channel plan, or back as it was (CHPLAN_OFF).
 * A plan entered from another keeps the VFO saved by the first.
 */
static void _ui_planSet(uint8_t plan, bool *sync_rtx)
{
    channel_t *ch = dual_watch_focus_channel();
    int side = _ui_vfoSide(ch);
    uint8_t cur;
    uint16_t chan;

    if (side < 0)
    {
        _ui_quickNotice("Channels: VFO only");
        return;
    }
    cur = _ui_planOn(ch);
    if (plan == cur)
        return;
    if (plan == CHPLAN_OFF)
    {
        if (plan_vfo[side].saved)
            *ch = plan_vfo[side].ch;
        plan_vfo[side].plan = CHPLAN_OFF;
        plan_vfo[side].saved = false;
    }
    else
    {
        if (chanPlan_extended(plan) && !state.settings.extendedRx)
        {
            _ui_quickNotice("Needs extended RX");
            return;
        }
        if (cur == CHPLAN_OFF)
        {
            plan_vfo[side].ch = *ch;
            plan_vfo[side].saved = true;
        }
        if (!chanPlan_fromFreq(plan, ch->rx_frequency, &chan))
            chan = _ui_planHome(plan);
        ch->mode = OPMODE_FM;
        ch->bandwidth = chanPlan_bandwidth(plan);
        fm_tone_set(&ch->fm, false, FM_TONE_OFF, 0);
        fm_tone_set(&ch->fm, true, FM_TONE_OFF, 0);
        plan_vfo[side].plan = plan;
        _ui_planTune(ch, chan);
    }
    _ui_focusChannelChanged(ch, sync_rtx);
}

static int _ui_planEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= CHPLAN_NUM)
        return -1;
    sniprintf(buf, max_len, "%s", chanPlan_name(index));
    return 0;
}

/* Quick menu, long 5: the list of plans, the current one selected */
static void _ui_planList(void)
{
    channel_t *ch = dual_watch_focus_channel();

    if (_ui_vfoSide(ch) < 0)
    {
        _ui_quickNotice("Channels: VFO only");
        return;
    }
    macro_latched = false;
    macro_menu = false;
    ui_state.menu_selected = _ui_planOn(ch);
    state.ui_screen = MENU_CHAN_PLANS;
}

static void _ui_planListEvent(kbd_msg_t msg, bool *sync_rtx)
{
    if (msg.keys & (KEY_UP | KNOB_LEFT))
        _ui_menuUp(CHPLAN_NUM);
    else if (msg.keys & (KEY_DOWN | KNOB_RIGHT))
        _ui_menuDown(CHPLAN_NUM);
    else if (msg.keys & KEY_ESC)
        state.ui_screen = MAIN_VFO;
    else if (msg.keys & KEY_ENTER)
    {
        state.ui_screen = MAIN_VFO;
        _ui_planSet(ui_state.menu_selected, sync_rtx);
    }
}

/* FM at 6.25 kHz: the BK4819 of the C62 has the filter for it */
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
#define FM_HAS_6_25 true
#else
#define FM_HAS_6_25 false
#endif

/* Key 5 of the quick menu: next mode once let go, the plans when held */
static bool quick5_armed;
/* Key 6: 1 + the power (mW) before the press, 0 once used */
static uint32_t quick6_power;

static void _ui_fsm_menuMacro(kbd_msg_t msg, bool *sync_rtx)
{
    channel_t *mch = dual_watch_focus_channel();

    // If there is no keyboard left and right select the menu entry to edit
#if defined(CONFIG_UI_NO_KEYBOARD)
    if (msg.keys & KNOB_LEFT)
    {
        ui_state.macro_menu_selected--;
        ui_state.macro_menu_selected += 9;
        ui_state.macro_menu_selected %= 9;
    }
    if (msg.keys & KNOB_RIGHT)
    {
        ui_state.macro_menu_selected++;
        ui_state.macro_menu_selected %= 9;
    }
    if ((msg.keys & KEY_ENTER) && !msg.long_press)
        ui_state.input_number = ui_state.macro_menu_selected + 1;
    else
        ui_state.input_number = 0;
#else // CONFIG_UI_NO_KEYBOARD
    ui_state.input_number = input_getPressedNumber(msg);
    /*
     * 5: armed on the press, the next mode once let go; held, the list
     * of channel plans (and nothing more when let go). Only the long
     * press of 5 itself: the one of MONI, pressed just before, comes
     * with 5 held too.
     */
    if (msg.long_press && (msg.keys & KEY_5))
    {
        if (quick5_armed && input_isLongPressOf(msg, KEY_5))
        {
            quick5_armed = false;
            _ui_planList();
        }
        return;
    }
    if (ui_state.input_number == 5)
    {
        quick5_armed = true;
        return;
    }
    if (quick5_armed && !(msg.keys & KEY_5))
    {
        quick5_armed = false;
        ui_state.input_number = 5;
    }
    /*
     * 6 steps through the main powers on the press; held, it takes the
     * level just above the power before the press instead.
     */
    if (msg.long_press && (msg.keys & KEY_6))
    {
        if (input_isLongPressOf(msg, KEY_6) && quick6_power != 0)
        {
            mch->power = chanStep_power(quick6_power - 1, 1, true);
            quick6_power = 0;
            _ui_focusChannelChanged(mch, sync_rtx);
            _ui_quickValue(mch, 6);
        }
        return;
    }
#endif // CONFIG_UI_NO_KEYBOARD
    // CTCSS Encode/Decode Selection
    enum vpQueueFlags queueFlags = vp_getVoiceLevelQueueFlags();

#ifdef CONFIG_P25_RX
    /* P25: 1 NAC any or $293, 2 and 3 talkgroup down and up */
    if (mch->mode == OPMODE_P25 && ui_state.input_number >= 1 &&
        ui_state.input_number <= 3)
    {
        uint32_t tg = mch->dpmr_called & 0xFFFFu;

        if (ui_state.input_number == 1)
            mch->nxdn_src = (mch->nxdn_src != 0 &&
                             mch->nxdn_src <= 0xFFFu) ? 0 : 0x293u;
        else if (ui_state.input_number == 2)
            mch->dpmr_called = (tg > 1) ? tg - 1 : 1;
        else
            mch->dpmr_called = (tg < 65535) ? tg + 1 : 65535;
        _ui_focusChannelChanged(mch, sync_rtx);
        _ui_quickValue(mch, ui_state.input_number);
        return;
    }
#endif

    switch(ui_state.input_number)
    {
        case 1:
#ifdef CONFIG_NXDN
            if (mch->mode == OPMODE_NXDN)
            {
                mch->nxdn_ran = (uint8_t) ((mch->nxdn_ran + 1) & 63);
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_YSF
            /* C4FM: next data type (V/D1, DN, VW). */
            if (mch->mode == OPMODE_YSF)
            {
                mch->ysf_dt = ysf_dt_step(mch->ysf_dt, 1);
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_DMR
            /* DMR: group or private call. */
            if (mch->mode == OPMODE_DMR)
            {
                mch->nxdn_96 = (uint8_t) (_ui_dmrFlags(mch) ^ 0x10u);
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
            if(mch->mode == OPMODE_FM)
            {
                fm_tone_quickMode(&mch->fm, FM_HAS_DCS);
                _ui_focusChannelChanged(mch, sync_rtx);
                _ui_announceTone(mch, queueFlags | vpqIncludeDescriptions);
            }
            break;
        case 2:
#ifdef CONFIG_NXDN
            /* NXDN: talkgroup down (2) / up (3), as DMR and C4FM. */
            if (mch->mode == OPMODE_NXDN)
            {
                if (mch->nxdn_dst > 1)
                    mch->nxdn_dst--;
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_DPMR
            if (mch->mode == OPMODE_DPMR)
            {
                if (mch->dpmr_called > 1u)
                    mch->dpmr_called--;
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_YSF
            /* C4FM: DG-ID down, receive and transmit together. */
            if (mch->mode == OPMODE_YSF)
            {
                mch->ysf_tx_dgid =
                    (uint8_t) ((mch->ysf_tx_dgid + 127) & 127);
                mch->ysf_rx_dgid = mch->ysf_tx_dgid;
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_DMR
            /* DMR: talkgroup / contact down (TX destination). */
            if (mch->mode == OPMODE_DMR)
            {
                _ui_dmrStepTg(mch, -1);
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
            if (mch->mode == OPMODE_FM)
            {
                fm_tone_quickValue(&mch->fm, -1);
                _ui_focusChannelChanged(mch, sync_rtx);
                _ui_announceTone(mch, queueFlags);
            }
            break;

        case 3:
#ifdef CONFIG_NXDN
            if (mch->mode == OPMODE_NXDN)
            {
                if (mch->nxdn_dst < 65519)
                    mch->nxdn_dst++;
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_DPMR
            if (mch->mode == OPMODE_DPMR)
            {
                if (mch->dpmr_called < 16777215u)
                    mch->dpmr_called++;
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_YSF
            /* C4FM: DG-ID up, receive and transmit together. */
            if (mch->mode == OPMODE_YSF)
            {
                mch->ysf_tx_dgid =
                    (uint8_t) ((mch->ysf_tx_dgid + 1) & 127);
                mch->ysf_rx_dgid = mch->ysf_tx_dgid;
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_DMR
            /* DMR: talkgroup / contact up (TX destination). */
            if (mch->mode == OPMODE_DMR)
            {
                _ui_dmrStepTg(mch, 1);
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
            if(mch->mode == OPMODE_FM)
            {
                fm_tone_quickValue(&mch->fm, 1);
                _ui_focusChannelChanged(mch, sync_rtx);
                _ui_announceTone(mch, queueFlags | vpqIncludeDescriptions);
            }
            break;
        case 4:
#ifdef CONFIG_DMR
            /* DMR: timeslot 1 or 2. */
            if (mch->mode == OPMODE_DMR)
            {
                mch->nxdn_96 = (uint8_t) (_ui_dmrFlags(mch) ^ 0x20u);
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_YSF
            if (mch->mode == OPMODE_YSF)
            {
                mch->ysf_narrow = mch->ysf_narrow ? 0 : 1;
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
#ifdef CONFIG_NXDN
            /* NXDN: 6.25 kHz (4800 bit/s) or 12.5 kHz (9600 bit/s). */
            if (mch->mode == OPMODE_NXDN)
            {
                mch->nxdn_96 = (uint8_t) (mch->nxdn_96 ^ 0x40u);
                _ui_focusChannelChanged(mch, sync_rtx);
                break;
            }
#endif
            if(mch->mode == OPMODE_FM)
            {
                /* 25, 12.5, then 6.25 kHz on the C62 */
                mch->bandwidth = chanStep_bandwidth(mch->bandwidth, -1,
                                                    FM_HAS_6_25);
                _ui_focusChannelChanged(mch, sync_rtx);
                vp_announceBandwidth(mch->bandwidth, queueFlags);
            }
            break;
        case 5:
            /* FM, then AM on the C62, then M17, then TETRA. */
            chan_dst_prepare(mch);
            _ui_cycle_mode(mch, true);
            /* Each mode keeps its own talkgroup (core/chan_dst.h) */
            chan_dst_follow(mch);
            _ui_focusChannelChanged(mch, sync_rtx);
            vp_announceRadioMode(mch->mode, queueFlags);
            break;
        case 6:
            quick6_power = mch->power + 1;
            mch->power = chanStep_power(mch->power, 1, false);
            _ui_focusChannelChanged(mch, sync_rtx);
            vp_announcePower(mch->power, queueFlags);
            break;
#ifdef CONFIG_SCREEN_BRIGHTNESS
        case 7:
            _ui_changeBrightness(-5);
            vp_announceSettingsInt(&currentLanguage->brightness, queueFlags,
                                   state.settings.brightness);
            break;
        case 8:
            _ui_changeBrightness(+5);
            vp_announceSettingsInt(&currentLanguage->brightness, queueFlags,
                                   state.settings.brightness);
            break;
#endif
        case 9:
            _ui_toggleLock();
            break;
    }
    if (ui_state.input_number >= 1 && ui_state.input_number <= 8)
        _ui_quickValue(mch, ui_state.input_number);
    if (msg.keys & KEY_0)
        _ui_copyVfo(sync_rtx);

#ifdef CONFIG_NXDN
    /* NXDN: the arrows take the RAN down / up (1 also takes it up). */
    if (mch->mode == OPMODE_NXDN &&
        (msg.keys & (KEY_LEFT | KEY_DOWN | KNOB_LEFT |
                     KEY_RIGHT | KEY_UP | KNOB_RIGHT)))
    {
        bool down = (msg.keys & (KEY_LEFT | KEY_DOWN | KNOB_LEFT)) != 0;

        mch->nxdn_ran = (uint8_t) ((mch->nxdn_ran + (down ? 63 : 1)) & 63);
        _ui_focusChannelChanged(mch, sync_rtx);
        _ui_quickValue(mch, 1);
        return;
    }
#endif

    /*
     * The squelch is FM's (and Auto's): on a digital channel the arrows
     * leave it alone, as the receiver does not use it.
     */
    if (!ui_modeHasSquelch(mch->mode))
        return;

#if defined(PLATFORM_TTWRPLUS)
    if(msg.keys & KEY_VOLDOWN)
#else
    if(msg.keys & KEY_LEFT || msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)
#endif // PLATFORM_TTWRPLUS
    {
#ifdef CONFIG_KNOB_ABSOLUTE // If the radio has an absolute position knob
        state.settings.sqlLevel = platform_getChSelector() - 1;
        if(state.settings.sqlLevel > SLEVEL_MAX)
            state.settings.sqlLevel = SLEVEL_MAX;
#endif // CONFIG_KNOB_ABSOLUTE
        if(state.settings.sqlLevel > 0)
        {
            state.settings.sqlLevel -= 1;
            *sync_rtx = true;
            vp_announceSquelch(state.settings.sqlLevel, queueFlags);
        }
        {
            char t[16];

            sniprintf(t, sizeof(t), "Squelch %u",
                      (unsigned)state.settings.sqlLevel);
            _ui_quickNotice(t);
        }
    }

#if defined(PLATFORM_TTWRPLUS)
    else if(msg.keys & KEY_VOLUP)
#else
    else if(msg.keys & KEY_RIGHT || msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
#endif // PLATFORM_TTWRPLUS
    {
#ifdef CONFIG_KNOB_ABSOLUTE
        state.settings.sqlLevel = platform_getChSelector() - 1;
        if(state.settings.sqlLevel > SLEVEL_MAX)
            state.settings.sqlLevel = SLEVEL_MAX;
#endif
        // Levels saved by older versions went up to 15
        if(state.settings.sqlLevel > SLEVEL_MAX)
            state.settings.sqlLevel = SLEVEL_MAX;

        if(state.settings.sqlLevel < SLEVEL_MAX)
        {
            state.settings.sqlLevel += 1;
            *sync_rtx = true;
            vp_announceSquelch(state.settings.sqlLevel, queueFlags);
        }
        {
            char t[16];

            sniprintf(t, sizeof(t), "Squelch %u",
                      (unsigned)state.settings.sqlLevel);
            _ui_quickNotice(t);
        }
    }
}

static void _ui_menuUp(uint16_t menu_entries)
{
    ui_state.menu_selected = _ui_rowStep(ui_state.menu_selected,
                                         menu_entries, -1);
    vp_playMenuBeepIfNeeded(ui_state.menu_selected==0);
}

static void _ui_menuDown(uint16_t menu_entries)
{
    ui_state.menu_selected = _ui_rowStep(ui_state.menu_selected,
                                         menu_entries, 1);
    vp_playMenuBeepIfNeeded(ui_state.menu_selected==0);
}

static void _ui_menuBack(uint8_t prev_state)
{
    if(ui_state.edit_mode)
    {
        ui_state.edit_mode = false;
    }
    else
    {
        // Return to previous menu; its position comes back with it
        state.ui_screen = prev_state;
        vp_playMenuBeepIfNeeded(true);
    }
}

/* TETRA short subscriber identities: 24 bits */
#define TETRA_SSI_MAX 16777215u

static int _ui_ceIsDvText(uint8_t field)
{
    return field == CE_DSTAR_UR || field == CE_DSTAR_RPT1 ||
           field == CE_DSTAR_RPT2 || field == CE_YSF_DEST ||
           field == CE_DPMR_OWN || field == CE_P25_NAC;
}

static int _ui_ceIsList(uint8_t field)
{
    return field == CE_MODE || field == CE_M17_CAN ||
           field == CE_M17_DEST || field == CE_TETRA_LIST ||
           field == CE_TETRA_GSSI || field == CE_ROAM ||
           field == CE_NXDN_RAN || field == CE_NXDN_SRC ||
           field == CE_NXDN_DST ||
           field == CE_YSF_RX || field == CE_YSF_TX ||
           field == CE_YSF_DEV || field == CE_YSF_DT ||
           field == CE_DMR_CC || field == CE_DMR_CALL ||
           field == CE_DMR_TS || field == CE_NXDN_BW ||
           field == CE_FM_BW ||
           field == CE_DMR_TG || field == CE_DMR_LIST ||
           field == CE_DPMR_CALLED ||
           field == CE_IDENTITY || field == CE_POWER ||
           field == CE_FM_RX_TYPE || field == CE_FM_RX_TONE ||
           field == CE_FM_TX_TYPE || field == CE_FM_TX_TONE;
}

/*
 * The channel editor's numeric rows, typed or stepped: NXDN RAN, source
 * and called IDs, C4FM DG-IDs, M17 CAN, DMR colour code and talkgroup,
 * dPMR called ID, P25 talkgroup.
 */
static bool _ui_ceNumField(const channel_t *ch, uint8_t field, uint32_t *v,
                           uint32_t *min, uint32_t *max)
{
    *min = 0;
    switch (field)
    {
        case CE_NXDN_RAN:
            *v = ch->nxdn_ran;
            *max = 63;
            return true;
        case CE_NXDN_SRC:
            *v = ch->nxdn_src;
            *max = NXDN_UNIT_MAX;
            return true;
        case CE_NXDN_DST:
            *v = ch->nxdn_dst;
            *max = NXDN_ID_MAX;
            return true;
        case CE_YSF_RX:
            *v = ch->ysf_rx_dgid;
            *max = YSF_DGID_MAX;
            return true;
        case CE_YSF_TX:
            *v = ch->ysf_tx_dgid;
            *max = YSF_DGID_MAX;
            return true;
        case CE_DPMR_CALLED:
            /* The P25 talkgroup (16 bits), or the dPMR called ID */
            if (ch->mode == OPMODE_P25)
            {
                *v = ch->dpmr_called & 0xFFFFu;
                *min = 1;
                *max = P25_TG_MAX;
            }
            else
            {
                *v = ch->dpmr_called & DPMR_ID_MAX;
                *max = DPMR_ID_MAX;
            }
            return true;
        case CE_M17_CAN:
            *v = ch->m17.txCan;
            *max = 15;
            return true;
        case CE_TETRA_GSSI:
            *v = chan_dst_tetraGssi(ch);
            *max = TETRA_SSI_MAX;
            return true;
#ifdef CONFIG_DMR
        case CE_DMR_CC:
            *v = _ui_dmrFlags(ch) & 15u;
            *max = 15;
            return true;
        case CE_DMR_TG:
            *v = ch->dpmr_called & DMR_ID_MAX;
            *min = 1;
            *max = DMR_ID_MAX;
            return true;
#endif
        default:
            return false;
    }
}

#ifdef CONFIG_TETRA
/* TETRA menu: the own ISSI, or the one group listened to. */
static uint32_t _ui_tetraId(const channel_t *ch, uint8_t item)
{
    return (item == T_GSSI) ? chan_dst_tetraGssi(ch) : ch->tetra.issi;
}

static void _ui_tetraSetId(channel_t *ch, uint8_t item, uint32_t v)
{
    if (item == T_GSSI)
        chan_dst_setTetraGssi(ch, v);
    else
        ch->tetra.issi = v;
}
#endif

static void _ui_ceSetNum(channel_t *ch, uint8_t field, uint32_t v)
{
    switch (field)
    {
        case CE_NXDN_RAN:
            ch->nxdn_ran = (uint8_t) v;
            break;
        case CE_NXDN_SRC:
            ch->nxdn_src = (uint16_t) v;
            break;
        case CE_NXDN_DST:
            ch->nxdn_dst = (uint16_t) v;
            break;
        case CE_DPMR_CALLED:
            ch->dpmr_called = v;
            break;
        case CE_YSF_RX:
            ch->ysf_rx_dgid = (uint8_t) v;
            break;
        case CE_YSF_TX:
            ch->ysf_tx_dgid = (uint8_t) v;
            break;
        case CE_M17_CAN:
            ch->m17.txCan = (uint8_t) v;
            ch->m17.rxCan = (uint8_t) v;
            break;
        case CE_TETRA_GSSI:
            chan_dst_setTetraGssi(ch, v);
            break;
#ifdef CONFIG_DMR
        case CE_DMR_CC:
            ch->nxdn_96 = (uint8_t) ((_ui_dmrFlags(ch) & 0xF0u) | (v & 15u));
            break;
        case CE_DMR_TG:
            ch->dpmr_called = v;
            break;
#endif
        default:
            break;
    }
}

static unsigned long _ui_parseU(const char *s, unsigned long maxv)
{
    unsigned long v = 0;

    while (*s == ' ' || *s == '_')
        s++;
    while (*s >= '0' && *s <= '9')
    {
        v = v * 10u + (unsigned long)(*s - '0');
        if (v > maxv)
            return maxv;
        s++;
    }
    return v;
}

static void _ui_ceLoadText(channel_t *ch, uint8_t field);
static void _ui_ceApplyText(channel_t *ch, uint8_t field);

void _ui_textInputReset(char *buf, size_t bufSize)
{
    ui_state.input_number = 0;
    ui_state.input_position = 0;
    ui_state.input_set = 0;
    ui_state.last_keypress = 0;
    memset(buf, 0, bufSize);
    buf[0] = '_';
}

/*
 * Edit an existing value: the cursor goes on its last character, as if
 * it had just been typed. Delete then removes one character at a time
 * and a new key appends. With the cursor left at 0, delete blanked the
 * whole field and the old text came back with the next key.
 */
static void _ui_textInputResume(char *buf)
{
    size_t len = strlen(buf);

    while (len > 0 && (buf[len - 1] == ' ' || buf[len - 1] == '_'))
        buf[--len] = '\0';
    if (len == 0)
    {
        buf[0] = '_';
        ui_state.input_position = 0;
        ui_state.last_keypress = 0;
        return;
    }
    ui_state.input_position = (uint8_t) (len - 1);
    ui_state.input_set = 0;
    /* Long ago: the next key starts a new character. */
    ui_state.last_keypress = 1;
}

#ifdef UI_OWN_BANKS
/* Roaming of a channel: Off, then each bank in use, round. */
static void _ui_ceRoamStep(channel_t *ch, int dir)
{
    uint8_t n = scan_banks_count(&state.scan_banks);
    uint8_t slot = roam_chan_slot(ch);
    int row = 0;                        /* 0: Off */

    if (slot < SCAN_BANK_MAX && state.scan_banks.b[slot].used)
        row = scan_banks_row_of(&state.scan_banks, slot) + 1;
    row = (row + (dir > 0 ? 1 : n)) % (n + 1);
    slot = (row == 0) ? SCAN_BANK_MAX
                      : scan_banks_slot_at(&state.scan_banks,
                                           (uint8_t)(row - 1));
    roam_chan_set(ch, slot);
}
#endif

static void _ui_ceListStep(channel_t *ch, uint8_t field, int dir)
{
    int v;

    switch (field)
    {
        case CE_MODE:
        {
            uint8_t modes[14];
            uint8_t n = 0;
            uint8_t i;
            int at = 0;

            modes[n++] = OPMODE_FM;
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
            modes[n++] = OPMODE_AM;
            modes[n++] = OPMODE_USB;
            modes[n++] = OPMODE_LSB;
#endif
#ifdef CONFIG_DSTAR
            modes[n++] = OPMODE_DSTAR;
#endif
#ifdef CONFIG_NXDN
            modes[n++] = OPMODE_NXDN;
#endif
#ifdef CONFIG_DPMR
            modes[n++] = OPMODE_DPMR;
#endif
#ifdef CONFIG_YSF
            modes[n++] = OPMODE_YSF;
#endif
#ifdef CONFIG_DMR
            modes[n++] = OPMODE_DMR;
#endif
#ifdef CONFIG_P25_RX
            modes[n++] = OPMODE_P25;
#endif
#ifdef CONFIG_M17
            modes[n++] = OPMODE_M17;
#endif
#ifdef CONFIG_TETRA
            modes[n++] = OPMODE_TETRA;
#endif
#ifdef CONFIG_DVAUTO
            modes[n++] = OPMODE_AUTO;
#endif
            for (i = 0; i < n; i++)
            {
                if (modes[i] == ch->mode)
                    at = (int) i;
            }
            at += (dir > 0) ? 1 : -1;
            if (at < 0)
                at = (int) n - 1;
            if (at >= (int) n)
                at = 0;
            /* Each mode keeps its own talkgroup (core/chan_dst.h) */
            chan_dst_setMode(ch, modes[at]);
#ifdef CONFIG_P25_RX
            /* The NXDN source field holds the NAC: the default, any */
            if (ch->mode == OPMODE_P25)
                ch->nxdn_src = 0;
#endif
            break;
        }
        case CE_M17_CAN:
            ch->m17.txCan = (uint8_t) ((ch->m17.txCan +
                                        (dir > 0 ? 1 : 15)) % 16);
            ch->m17.rxCan = ch->m17.txCan;
            break;
        case CE_M17_DEST:
            ch->m17_mod = (uint8_t) ((ch->m17_mod +
                                      (dir > 0 ? 1 : 26)) % 27);
            break;
#ifdef UI_OWN_BANKS
        case CE_ROAM:
            _ui_ceRoamStep(ch, dir);
            break;
#endif
        case CE_TETRA_GSSI:
        {
            int64_t t = (int64_t) chan_dst_tetraGssi(ch) + dir;

            if (t < 0)
                t = 0;
            if (t > (int64_t) TETRA_SSI_MAX)
                t = TETRA_SSI_MAX;
            chan_dst_setTetraGssi(ch, (uint32_t) t);
            break;
        }
        case CE_TETRA_LIST:
#ifdef CONFIG_TETRA
            /* A list picked takes over from the single group */
            chan_dst_setTetraGssi(ch, 0);
            if (dir > 0)
                ch->tetra.list_index =
                    (uint8_t) ((ch->tetra.list_index + 1) %
                               (TETRA_LIST_MAX + 1));
            else if (ch->tetra.list_index == 0)
                ch->tetra.list_index = TETRA_LIST_MAX;
            else
                ch->tetra.list_index--;
            ch->tetra.listen_all = (ch->tetra.list_index == 0);
#endif
            break;
        case CE_NXDN_RAN:
            /* One step wraps round, a long one stops at the ends */
            v = (int) ch->nxdn_ran + dir;
            if (v < 0)
                v = (dir == -1) ? 63 : 0;
            if (v > 63)
                v = (dir == 1) ? 0 : 63;
            ch->nxdn_ran = (uint8_t) v;
            break;
        case CE_NXDN_SRC:
            v = (int) ch->nxdn_src + dir;
            if (v < 0)
                v = 0;
            if (v > NXDN_UNIT_MAX)
                v = NXDN_UNIT_MAX;
            ch->nxdn_src = (uint16_t) v;
            break;
        case CE_NXDN_DST:
            v = (int) ch->nxdn_dst + dir;
            if (v < 0)
                v = 0;
            if (v > NXDN_ID_MAX)
                v = NXDN_ID_MAX;
            ch->nxdn_dst = (uint16_t) v;
            break;
        case CE_YSF_RX:
            ch->ysf_rx_dgid = _ui_dgidStep(ch->ysf_rx_dgid, dir);
            break;
        case CE_YSF_TX:
            ch->ysf_tx_dgid = _ui_dgidStep(ch->ysf_tx_dgid, dir);
            break;
        case CE_DPMR_CALLED:
        {
            /* dPMR called ID, or the P25 talkgroup */
            uint32_t vmin, vmax, cur;
            int64_t t;

            if (!_ui_ceNumField(ch, field, &cur, &vmin, &vmax))
                break;
            t = (int64_t) cur + dir;
            if (t < (int64_t) vmin)
                t = vmin;
            if (t > (int64_t) vmax)
                t = vmax;
            ch->dpmr_called = (uint32_t) t;
            break;
        }
        case CE_YSF_DEV:
            ch->ysf_narrow = ch->ysf_narrow ? 0 : 1;
            break;
        case CE_YSF_DT:
            ch->ysf_dt = ysf_dt_step(ch->ysf_dt, dir);
            break;
        case CE_DMR_CC:
        {
            uint8_t f = _ui_dmrFlags(ch);

            ch->nxdn_96 = (uint8_t) ((f & 0xF0u) |
                                     ((f + (dir > 0 ? 1u : 15u)) & 15u));
            break;
        }
        case CE_DMR_CALL:
            ch->nxdn_96 = (uint8_t) (_ui_dmrFlags(ch) ^ 0x10u);
            break;
        case CE_DMR_TS:
            ch->nxdn_96 = (uint8_t) (_ui_dmrFlags(ch) ^ 0x20u);
            break;
        case CE_NXDN_BW:
            ch->nxdn_96 = (uint8_t) (ch->nxdn_96 ^ 0x40u);
            break;
        case CE_FM_BW:
            ch->bandwidth = chanStep_bandwidth(ch->bandwidth, dir,
                                               FM_HAS_6_25);
            break;
        case CE_DMR_TG:
        {
            /* Step through the contacts; the call type follows. */
            bool priv = (ch->nxdn_96 & 0x90u) == 0x90u;
            uint32_t cur = (ch->dpmr_called & DMR_ID_MAX) |
                           (priv ? DMR_CONTACT_PRIVATE : 0u);
            int at = -1;
            int i;

            for (i = 0; i < DMR_CONTACT_MAX; i++)
            {
                if (state.dmr.contacts[i].id != 0 &&
                    state.dmr.contacts[i].id == cur)
                {
                    at = i;
                    break;
                }
            }
            for (i = 0; i < DMR_CONTACT_MAX; i++)
            {
                if (at < 0)
                    at = dir > 0 ? 0 : DMR_CONTACT_MAX - 1;
                else
                    at = (at + (dir > 0 ? 1 : DMR_CONTACT_MAX - 1)) %
                         DMR_CONTACT_MAX;
                if (state.dmr.contacts[at].id != 0)
                {
                    uint32_t id = state.dmr.contacts[at].id;
                    uint8_t f = _ui_dmrFlags(ch) & (uint8_t) ~0x10u;

                    if (id & DMR_CONTACT_PRIVATE)
                        f |= 0x10u;
                    ch->nxdn_96 = f;
                    ch->dpmr_called = id & DMR_ID_MAX;
                    break;
                }
            }
            break;
        }
        case CE_DMR_LIST:
            v = (int) ch->nxdn_ran;
            if (v > DMR_LIST_MAX)
                v = 0;
            v += dir > 0 ? 1 : DMR_LIST_MAX;
            ch->nxdn_ran = (uint8_t) (v % (DMR_LIST_MAX + 1));
            break;
        case CE_IDENTITY:
            _ui_identityStep(ch, dir);
            break;
        case CE_FM_RX_TYPE:
        case CE_FM_TX_TYPE:
            fm_tone_stepType(&ch->fm, field == CE_FM_TX_TYPE, dir, FM_HAS_DCS);
            break;
        case CE_FM_RX_TONE:
        case CE_FM_TX_TONE:
            fm_tone_stepValue(&ch->fm, field == CE_FM_TX_TONE, dir);
            break;
        case CE_POWER:
            /* A power between two levels goes to the next one */
            ch->power = chanStep_power(ch->power, dir, true);
            break;
        default:
            break;
    }
    (void) v;
}

static void _ui_ceLoadText(channel_t *ch, uint8_t field)
{
    _ui_textInputReset(ui_state.new_callsign, sizeof(ui_state.new_callsign));
    switch (field)
    {
        case CE_NXDN_RAN:
            sniprintf(ui_state.new_callsign, 8, "%u", ch->nxdn_ran);
            break;
        case CE_NXDN_SRC:
            sniprintf(ui_state.new_callsign, 8, "%u", ch->nxdn_src);
            break;
        case CE_NXDN_DST:
            sniprintf(ui_state.new_callsign, 8, "%u", ch->nxdn_dst);
            break;
        case CE_DSTAR_UR:
            sniprintf(ui_state.new_callsign, 9, "%.8s", ch->dstar_ur);
            break;
        case CE_DSTAR_RPT1:
            sniprintf(ui_state.new_callsign, 9, "%.8s", ch->dstar_rpt1);
            break;
        case CE_DSTAR_RPT2:
            sniprintf(ui_state.new_callsign, 9, "%.8s", ch->dstar_rpt2);
            break;
        case CE_YSF_RX:
            sniprintf(ui_state.new_callsign, 8, "%u", ch->ysf_rx_dgid);
            break;
        case CE_YSF_TX:
            sniprintf(ui_state.new_callsign, 8, "%u", ch->ysf_tx_dgid);
            break;
        case CE_YSF_DEST:
            sniprintf(ui_state.new_callsign, 11, "%.10s", ch->ysf_dest);
            break;
        case CE_YSF_DEV:
            sniprintf(ui_state.new_callsign, 4, "%s",
                      ch->ysf_narrow ? "N" : "W");
            break;
        case CE_YSF_DT:
            sniprintf(ui_state.new_callsign, 4, "%u",
                      ysf_dt_usable(ch->ysf_dt));
            break;
        case CE_DPMR_OWN:
            sniprintf(ui_state.new_callsign, 12, "%lu",
                      (unsigned long) ch->dpmr_own);
            break;
        case CE_DPMR_CALLED:
            sniprintf(ui_state.new_callsign, 12, "%lu",
                      (unsigned long) ch->dpmr_called);
            break;
        case CE_P25_NAC:
            sniprintf(ui_state.new_callsign, 4, "%03X",
                      ch->nxdn_src ? (unsigned) (ch->nxdn_src & 0xFFFu)
                                   : 0x293u);
            break;
        default:
            break;
    }
    _ui_textInputResume(ui_state.new_callsign);
}

static void _ui_pad8(char *dst, const char *src)
{
    uint8_t i;

    memset(dst, ' ', 8);
    for (i = 0; i < 8 && src[i] && src[i] != '_'; i++)
        dst[i] = src[i];
}

static void _ui_ceApplyText(channel_t *ch, uint8_t field)
{
    const char *s = ui_state.new_callsign;

    _ui_textInputConfirm(ui_state.new_callsign);
    switch (field)
    {
        case CE_NXDN_RAN:
            ch->nxdn_ran = (uint8_t) _ui_parseU(s, 63);
            break;
        case CE_NXDN_SRC:
            ch->nxdn_src = (uint16_t) _ui_parseU(s, NXDN_UNIT_MAX);
            break;
        case CE_NXDN_DST:
            ch->nxdn_dst = (uint16_t) _ui_parseU(s, NXDN_ID_MAX);
            break;
        case CE_DSTAR_UR:
            _ui_pad8(ch->dstar_ur, s);
            break;
        case CE_DSTAR_RPT1:
            _ui_pad8(ch->dstar_rpt1, s);
            break;
        case CE_DSTAR_RPT2:
            _ui_pad8(ch->dstar_rpt2, s);
            break;
        case CE_YSF_RX:
            ch->ysf_rx_dgid = (uint8_t) _ui_parseU(s, YSF_DGID_MAX);
            break;
        case CE_YSF_TX:
            ch->ysf_tx_dgid = (uint8_t) _ui_parseU(s, YSF_DGID_MAX);
            break;
        case CE_YSF_DEST:
        {
            uint8_t i;

            memset(ch->ysf_dest, ' ', 10);
            for (i = 0; i < 10 && s[i] && s[i] != '_'; i++)
                ch->ysf_dest[i] = s[i];
            break;
        }
        case CE_YSF_DEV:
            ch->ysf_narrow = (s[0] == 'N' || s[0] == 'n') ? 1 : 0;
            break;
        case CE_YSF_DT:
            ch->ysf_dt = ysf_dt_usable((uint8_t) _ui_parseU(s, 3));
            break;
        case CE_DPMR_OWN:
            ch->dpmr_own = (uint32_t) _ui_parseU(s, 16777215ul);
            break;
        case CE_DPMR_CALLED:
            ch->dpmr_called = (uint32_t) _ui_parseU(s, 16777215ul);
            break;
        case CE_P25_NAC:
        {
            /* Hexadecimal, keypad letters A to F included */
            uint16_t nac = 0;
            uint8_t i;

            for (i = 0; i < 3 && s[i] && s[i] != '_'; i++)
            {
                char c = s[i];
                uint16_t d;

                if (c >= '0' && c <= '9')
                    d = (uint16_t) (c - '0');
                else if (c >= 'A' && c <= 'F')
                    d = (uint16_t) (c - 'A' + 10);
                else if (c >= 'a' && c <= 'f')
                    d = (uint16_t) (c - 'a' + 10);
                else
                    break;
                nac = (uint16_t) ((nac << 4) | d);
            }
            ch->nxdn_src = nac;
            break;
        }
        default:
            break;
    }
}

void _ui_textInputKeypad(char *buf, uint16_t max_len, kbd_msg_t msg,
                         bool callsign)
{
    long long now = getTick();
    // Get currently pressed number key
    uint8_t num_key = input_getPressedChar(msg);
    bool started = ui_state.last_keypress != 0;

    bool key_timeout = ((now - ui_state.last_keypress) >= input_longPressTimeout);
    bool same_key = ui_state.input_number == num_key;
    // Get number of symbols related to currently pressed key
    uint8_t num_symbols = 0;
    if(callsign)
    {
        num_symbols = strlen(symbols_ITU_T_E161_callsign[num_key]);
        if(num_symbols == 0)
            return;
    }
    else
        num_symbols = strlen(symbols_ITU_T_E161[num_key]);

    /*
     * One letter (M17 module): another key replaces it. The first
     * press is not treated as a timeout, or a 1-char field never opens.
     */
    if (max_len == 1 && started && !same_key)
    {
        ui_state.input_position = 0;
        ui_state.input_set = 0;
    }
    else if ((ui_state.input_position >= max_len) ||
             (started &&
              (ui_state.input_position == (uint8_t)(max_len - 1)) &&
              (key_timeout || !same_key)))
    {
        return;
    }

    // Skip keypad logic for first keypress
    if(started)
    {
        // Same key pressed and timeout not expired: cycle over chars of current key
        if(same_key && !key_timeout)
        {
            ui_state.input_set = (ui_state.input_set + 1) % num_symbols;
        }
        else if (max_len == 1)
        {
            ui_state.input_set = 0;
        }
        // Different key pressed: save current char and change key
        else
        {
            ui_state.input_position += 1;
            ui_state.input_set = 0;
        }
    }
    // Show current character on buffer
    if(callsign)
        buf[ui_state.input_position] = symbols_ITU_T_E161_callsign[num_key][ui_state.input_set];
    else
    {
        buf[ui_state.input_position] = symbols_ITU_T_E161[num_key][ui_state.input_set];
    }
    // Announce the character
    vp_announceInputChar(buf[ui_state.input_position]);
    // Update reference values
    ui_state.input_number = num_key;
    ui_state.last_keypress = now;
}

#ifdef CONFIG_DMR
/* One more digit of a 24-bit DMR ID typed in new_offset. */
static void _ui_dmrIdDigit(kbd_msg_t msg)
{
    uint32_t v = (uint32_t) ui_state.new_offset * 10u +
                 input_getPressedNumber(msg);

    if (v <= DMR_ID_MAX)
        ui_state.new_offset = v;
}
#endif

/* Numeric IDs: a digit key types that digit, no multi-tap. */
static void _ui_numInputDigit(char *buf, uint8_t maxlen, uint8_t digit)
{
    size_t len = strlen(buf);

    if (len == 1 && buf[0] == '_')
        len = 0;
    if (len >= maxlen)
        return;
    buf[len] = (char) ('0' + digit);
    buf[len + 1] = '\0';
    ui_state.input_position = (uint8_t) len;
    ui_state.input_set = 0;
    ui_state.last_keypress = 1;
}

void _ui_textInputConfirm(char *buf)
{
    buf[ui_state.input_position + 1] = '\0';
}

void _ui_textInputDel(char *buf)
{
    // announce the char about to be backspaced.
    // Note this assumes editing callsign.
    // If we edit a different buffer which allows the underline char, we may
    // not want to exclude it, but when editing callsign, we do not want to say
    // underline since it means the field is empty.
    if(buf[ui_state.input_position]
    && buf[ui_state.input_position]!='_')
        vp_announceInputChar(buf[ui_state.input_position]);

    buf[ui_state.input_position] = '\0';
    // Move back input cursor
    if(ui_state.input_position > 0)
    {
        ui_state.input_position--;
    // If we deleted the initial character, reset starting condition
    }
    else
        ui_state.last_keypress = 0;
    ui_state.input_set = 0;
}

static void _ui_numberInputKeypad(uint32_t *num, kbd_msg_t msg)
{
    long long now = getTick();

#ifdef CONFIG_UI_NO_KEYBOARD
    // If knob is turned, increment or Decrement
    if (msg.keys & KNOB_LEFT)
    {
        *num = *num + 1;
        if (*num % 10 == 0)
            *num = *num - 10;
    }

    if (msg.keys & KNOB_RIGHT)
    {
        if (*num == 0)
            *num = 9;
        else
        {
            *num = *num - 1;
            if (*num % 10 == 9)
                *num = *num + 10;
        }
    }

    // If enter is pressed, advance to the next digit
    if (msg.keys & KEY_ENTER)
    {
        uint32_t tmp = 0;
        if (!__builtin_mul_overflow(*num, 10, &tmp))
            *num = tmp;
    }

    // Announce the character
    vp_announceInputChar('0' + *num % 10);

    // Update reference values
    ui_state.input_number = *num % 10;
#else
    // Get currently pressed number key
    uint8_t num_key = input_getPressedNumber(msg);

    uint32_t tmp = 0;

    // Add a another digit onto the offset only if
    // it won't cause an overflow
    if (__builtin_mul_overflow(*num, 10, &tmp) ||
        __builtin_add_overflow(tmp, num_key, &tmp))
        return;

    *num = tmp;

    // Announce the character
    vp_announceInputChar('0' + num_key);

    // Update reference values
    ui_state.input_number = num_key;
#endif

    ui_state.last_keypress = now;
}

static void _ui_numberInputDel(uint32_t *num)
{
    // announce the digit about to be backspaced.
    vp_announceInputChar('0' + *num % 10);

    // Move back input cursor
    if(ui_state.input_position > 0)
        ui_state.input_position--;
    else
        ui_state.last_keypress = 0;

    ui_state.input_set = 0;
}

void ui_init()
{
    last_event_tick = getTick();
    redraw_needed = true;
    _ui_calculateLayout(&layout_full);
    _ui_slimLayout(&layout_slim, &layout_full);
    layout = layout_full;
    layout_ready = true;
    // Initialize struct ui_state to all zeroes
    // This syntax is called compound literal
    // https://stackoverflow.com/questions/6891720/initialize-reset-struct-to-zero-null
    ui_state = (const struct ui_state_t){ 0 };
#ifdef CONFIG_CONTACTS_DB
    /* Check the image and replay the journal now, off the UI stack. */
    contacts_init();
#endif
}

void ui_drawSplashScreen()
{
    gfx_clearScreen();

    #if CONFIG_SCREEN_HEIGHT > 64
    static const point_t    logo_orig = {0, (CONFIG_SCREEN_HEIGHT / 2) - 6};
    static const point_t    call_orig = {0, CONFIG_SCREEN_HEIGHT - 8};
    static const fontSize_t logo_font = FONT_SIZE_12PT;
    static const fontSize_t call_font = FONT_SIZE_8PT;
    #else
    static const point_t    logo_orig = {0, 19};
    static const point_t    call_orig = {0, CONFIG_SCREEN_HEIGHT - 8};
    static const fontSize_t logo_font = FONT_SIZE_8PT;
    static const fontSize_t call_font = FONT_SIZE_6PT;
    #endif

    gfx_print(logo_orig, logo_font, TEXT_ALIGN_CENTER, yellow_fab413, "O P N\nR T X");
    {
        const char *call = state.settings.callsign;
#ifdef CONFIG_IDENTITIES
        identity_t id;
        char       buf[sizeof(state.settings.callsign)];
        size_t     n = 0;

        identity_resolve(&state.identities, 0, &id);
        while (n < IDENTITY_CALL_LEN && n + 1 < sizeof(buf) &&
               id.callsign[n] != '\0' && id.callsign[n] != ' ')
        {
            buf[n] = id.callsign[n];
            n++;
        }
        buf[n] = '\0';
        if (n > 0)
            call = buf;
#endif
        gfx_print(call_orig, call_font, TEXT_ALIGN_CENTER, color_white,
                  call);
    }

    vp_announceSplashScreen();
}

void ui_saveState()
{
    last_state = state;

    /* Reverse, mono: the main screens show the frequencies in use. */
    if (state.ui_screen == MAIN_VFO || state.ui_screen == MAIN_MEM)
    {
        freq_dir_apply(state.dw_side_b, &last_state.channel,
                       state.channel_is_mem ? (int)state.channel_index
                                            : FREQ_DIR_VFO);
        freq_dir_apply(!state.dw_side_b, &last_state.dw_channel,
                       state.dw_is_mem ? (int)state.dw_channel_index
                                       : FREQ_DIR_VFO);
    }

    /* Sweeping: show the frequency or the channel going by. */
    if (scan_is_on())
    {
        scanView_t v;

        scan_view(&v);
        if (v.phase == SCAN_SWEEP)
        {
            /* In dual watch the other side may hold the receiver. */
            bool here = !v.dual || last_state.dw_side_b == v.side_b;
            channel_t *ch = here ? &last_state.channel
                                 : &last_state.dw_channel;
            int64_t off = (int64_t)ch->tx_frequency -
                          (int64_t)ch->rx_frequency;

            ch->rx_frequency = v.freq;
            ch->tx_frequency = (freq_t)((int64_t)v.freq + off);
            if (v.mem)
            {
                memcpy(ch->name, v.name, sizeof(ch->name));
                if (here)
                {
                    last_state.channel_is_mem = true;
                    last_state.channel_index = mem_list.sel[v.pos];
                }
                else
                {
                    last_state.dw_is_mem = true;
                    last_state.dw_channel_index = mem_list.sel[v.pos];
                }
            }
        }
    }
}

#ifdef CONFIG_GPS
static uint16_t priorGPSSpeed = 0;
static int16_t  priorGPSAltitude = 0;
static int16_t  priorGPSDirection = 500; // impossible value init.
static uint8_t  priorGPSFixQuality= 0;
static uint8_t  priorGPSFixType = 0;
static uint8_t  priorSatellitesInView = 0;
static uint32_t vpGPSLastUpdate = 0;

static enum vpGPSInfoFlags GetGPSDirectionOrSpeedChanged()
{
    if (!state.settings.gps_enabled)
        return vpGPSNone;

    uint32_t now = getTick();
    if (now - vpGPSLastUpdate < 8000)
        return vpGPSNone;

    enum vpGPSInfoFlags whatChanged = vpGPSNone;

    if (state.gps_data.fix_quality != priorGPSFixQuality)
    {
        whatChanged |= vpGPSFixQuality;
        priorGPSFixQuality= state.gps_data.fix_quality;
    }

    if (state.gps_data.fix_type != priorGPSFixType)
    {
        whatChanged |= vpGPSFixType;
        priorGPSFixType = state.gps_data.fix_type;
    }

    if (state.gps_data.speed != priorGPSSpeed)
    {
        whatChanged |= vpGPSSpeed;
        priorGPSSpeed = state.gps_data.speed;
    }

    if (state.gps_data.altitude != priorGPSAltitude)
    {
        whatChanged |= vpGPSAltitude;
        priorGPSAltitude = state.gps_data.altitude;
    }

    if (state.gps_data.tmg_true != priorGPSDirection)
    {
        whatChanged |= vpGPSDirection;
        priorGPSDirection = state.gps_data.tmg_true;
    }

    if (state.gps_data.satellites_in_view != priorSatellitesInView)
    {
        whatChanged |= vpGPSSatCount;
        priorSatellitesInView = state.gps_data.satellites_in_view;
    }

    if (whatChanged)
        vpGPSLastUpdate=now;

    return whatChanged;
}
#endif // CONFIG_GPS

static void _ui_openVfoDigit(uint8_t number)
{
    state.ui_screen = MAIN_VFO_INPUT;
    ui_state.input_position = 1;
    ui_state.input_set = SET_RX;
    vp_announceInputReceiveOrTransmit(false, vpqInit);
    vp_queueInteger(number);
    vp_play();
    ui_state.new_rx_frequency = 0;
    ui_state.new_tx_frequency = 0;
    ui_state.input_number = number;
    ui_state.new_rx_frequency = _ui_freq_add_digit(ui_state.new_rx_frequency,
                                                   ui_state.input_position,
                                                   ui_state.input_number);
    /* A second digit may come before this one is drawn */
    strcpy(ui_state.new_rx_freq_buf,
           (_ui_freq_digits() >= 8) ? ">Rx:____.____" : ">Rx:___.____");
    ui_state.new_rx_freq_buf[4] = (char)('0' + number);
}

/**
 * VFO that should follow the spectrum centre. A memory channel is left
 * unchanged; its saved VFO snapshot moves instead.
 */
static channel_t *_ui_spectrum_vfo(void)
{
    channel_t *fch = dual_watch_focus_channel();

    if (fch == &state.dw_channel)
        return state.dw_is_mem ? &state.dw_vfo_channel : &state.dw_channel;
    return state.channel_is_mem ? &state.vfo_channel : &state.channel;
}

/*
 * Long * starts or stops the scan, so a short * acts on release.
 * While the scan runs it takes the keys: Esc stops and goes back to the
 * starting channel, OK stops on the channel heard, Up/Down/knob go on
 * at once, P2 skips the channel until the scan stops.
 */
static bool star_armed = false;
static bool hash_armed = false;

static bool _ui_channelValidConst(const channel_t *ch);

static void _ui_scanStopped(bool keep, bool *sync_rtx)
{
    scan_stop(keep, sync_rtx);
    /* The screen of the focused VFO, which may not be the one scanned. */
    state.ui_screen = _ui_focusIsMem() ? MAIN_MEM : MAIN_VFO;
    state.tuner_mode = _ui_focusIsMem() ? CH : VFO;
}

/* Name of the range a VFO scan went on with, shown for a while. */
#define RANGE_BUBBLE_MS 1500
#define QUICK_BUBBLE_MS 1000
static char      range_bubble[28];
static long long range_bubble_end;

static bool _ui_scanIsVfo(void)
{
    scanView_t v;

    scan_view(&v);
    return !v.mem;
}

/* Focus A/B (or VFO 1/2) toggle after the scan stopped on a short *. */
static void _ui_toggleVfo(bool *sync_rtx)
{
    if (state.settings.dual_watch)
    {
        dual_watch_toggle_focus();
        return;
    }
    dual_watch_swap(sync_rtx);
    /*
     * The other VFO may be in the other mode (frequency or channel):
     * the screen and the tuner follow it, else the old one stays shown.
     */
    if (state.ui_screen == MAIN_VFO || state.ui_screen == MAIN_MEM)
    {
        state.ui_screen = _ui_focusIsMem() ? MAIN_MEM : MAIN_VFO;
        state.tuner_mode = _ui_focusIsMem() ? CH : VFO;
    }
}

/* A main-screen notice (lock, VFO copy, scan range or bank). */
static void _ui_mainNotice(const char *text)
{
    sniprintf(range_bubble, sizeof(range_bubble), "%s", text);
    range_bubble_end = getTick() + RANGE_BUBBLE_MS;
}

/* The value a quick menu key set, about a second, over the menu. */
static void _ui_quickNotice(const char *text)
{
    sniprintf(range_bubble, sizeof(range_bubble), "%s", text);
    range_bubble_end = getTick() + QUICK_BUBBLE_MS;
}

/* Keypad lock: long *, or MONI + 9. */
static void _ui_toggleLock(void)
{
    ui_state.input_locked = !ui_state.input_locked;
    _ui_mainNotice(ui_state.input_locked ? "Locked" : "Unlocked");
}

/*
 * Short # released on a main screen, not transmitting: the destination
 * module of the M17 VFO or channel. On a channel it lasts until another
 * channel is loaded: the saved one is not written. The 1750 Hz tone of #
 * is sent only while transmitting (the main screens handle # then, at the
 * press).
 */
static void _ui_hashShort(void)
{
#ifdef CONFIG_DMR
    /* DMR: listen to the other timeslot, when both are busy */
    if (dual_watch_focus_channel()->mode == OPMODE_DMR)
    {
        uint8_t ts = dmrStatus_switchSlot(getTick());

        if (ts != 0)
        {
            char t[8];

            sniprintf(t, sizeof(t), "TS%u", (unsigned)ts);
            vp_beep(BEEP_KEY_GENERIC, SHORT_BEEP);
            _ui_mainNotice(t);
        }
        return;
    }
#endif
#ifdef CONFIG_M17
    if (dual_watch_focus_channel()->mode == OPMODE_M17)
    {
        ui_state.edit_mode = true;
        m17_hash_released = true;
        _ui_textInputReset(ui_state.new_callsign,
                           sizeof(ui_state.new_callsign));
        vp_announceM17Info(NULL, ui_state.edit_mode,
                           vp_getVoiceLevelQueueFlags());
    }
#endif
}

static bool _ui_numShown(void);

/*
 * * and # on the main screens, before the other keys.
 *   * short: switch VFO. During a scan in dual watch the scan stays on
 *   its VFO and goes on in the background while the other VFO is used
 *   as usual (Enter or Esc stop it); without dual watch: stop, switch;
 *   * long: keypad lock;
 *   # long: start the scan; during a scan, stop it back at the start;
 *   # short during a scan: skip the frequency or channel heard.
 * Short * and # act when released, so a long press does only its own
 * action. While transmitting # is the 1750 Hz tone and nothing else:
 * holding it for a repeater never starts a scan.
 */
static bool _ui_scanKeys(kbd_msg_t msg, bool *sync_rtx)
{
    bool ptt = platform_getPttStatus();

    if (msg.long_press && msg.keys == KEY_STAR)
    {
        star_armed = false;
        _ui_toggleLock();
        return true;
    }

    /*
     * Scan in the background, focus on the other VFO: that VFO works as
     * usual (frequency, mode, menus), * comes back, Enter (OK) keeps the
     * channel the scan is on and Esc goes back where it started. Long #
     * does nothing there: one scan at a time.
     */
    if (scan_is_on() && !scan_focus_here())
    {
        bool typing = _ui_numShown();

        if (msg.long_press && msg.keys == KEY_HASH)
            return true;
        if (!typing && (msg.keys & KEY_ESC) && !msg.long_press)
        {
            _ui_scanStopped(false, sync_rtx);
            return true;
        }
        if (!typing && (msg.keys & KEY_ENTER) && !msg.long_press)
        {
            _ui_scanStopped(true, sync_rtx);
            return true;
        }
        /* *, short #, and the release of a key: as outside a scan. */
        goto no_scan;
    }

    if (scan_is_on())
    {
        if (msg.keys == 0)
        {
            /*
             * Short * released. Dual watch: the focus goes to the other
             * VFO, the scan goes on on this one. Otherwise stop, as any
             * key does on most radios, and switch VFO; the channel heard
             * is kept, otherwise the scan goes back where it started.
             */
            if (star_armed)
            {
                star_armed = false;
                if (state.settings.dual_watch)
                {
                    dual_watch_toggle_focus();
                    *sync_rtx = true;
                }
                else
                {
                    scanView_t v;

                    scan_view(&v);
                    _ui_scanStopped(v.phase != SCAN_SWEEP, sync_rtx);
                    _ui_toggleVfo(sync_rtx);
                }
            }
            if (hash_armed)
            {
                hash_armed = false;
                scan_next(true);
            }
            return true;
        }
        if (msg.keys == KEY_STAR && !msg.long_press)
        {
            star_armed = true;
            return true;
        }
        if (msg.keys == KEY_HASH)
        {
            hash_armed = !msg.long_press;
            if (msg.long_press)
                _ui_scanStopped(false, sync_rtx);
            return true;
        }
        if (msg.keys & KEY_ESC)
            _ui_scanStopped(false, sync_rtx);
        else if (msg.keys & KEY_ENTER)
            _ui_scanStopped(true, sync_rtx);
        else if (msg.long_press)
            return true;
        else if (msg.keys & (KEY_UP | KEY_DOWN | KNOB_LEFT | KNOB_RIGHT))
            scan_direction((msg.keys & (KEY_DOWN | KNOB_LEFT)) != 0,
                           sync_rtx);
        else if ((msg.keys & (KEY_F1 | KEY_F2)) && _ui_scanIsVfo())
        {
            /* VFO scan: P1/P2 = previous/next range, None included. */
            if (scan_cycle_range((msg.keys & KEY_F2) != 0, range_bubble,
                                 sizeof(range_bubble), sync_rtx))
                range_bubble_end = getTick() + RANGE_BUBBLE_MS;
        }
        else if (msg.keys & KEY_F1)
        {
            /* Memory scan: P1 = next bank, all the channels included. */
            if (scan_cycle_bank(true, range_bubble, sizeof(range_bubble),
                                sync_rtx))
                range_bubble_end = getTick() + RANGE_BUBBLE_MS;
        }
        else if (msg.keys & KEY_F2)
            scan_next(true);
        star_armed = false;
        hash_armed = false;
        return true;
    }

no_scan:
    if (msg.keys == KEY_HASH && !ptt)
    {
        if (msg.long_press)
        {
            hash_armed = false;
            if (_ui_scanStart(sync_rtx))
                state.pttDisable = false;
        }
        else
        {
            hash_armed = true;
        }
        return true;
    }
    if (hash_armed && !(msg.keys & KEY_HASH))
    {
        hash_armed = false;
        if (msg.keys == 0)
        {
            _ui_hashShort();
            return true;
        }
    }
    if (msg.keys == KEY_STAR && !msg.long_press)
    {
        star_armed = true;
        return true;
    }
    if (star_armed && !(msg.keys & KEY_STAR))
    {
        star_armed = false;
        if (msg.keys == 0)
        {
            /*
             * Dual watch on: toggle edit/TX focus A <-> B.
             * Dual watch off: swap the two stored VFOs so the
             * second memory stays reachable as VFO 1 / VFO 2.
             */
            _ui_toggleVfo(sync_rtx);
            return true;
        }
    }
    return false;
}

/*
 * Keypad locked, main screens: long * unlocks, # in FM keeps the 1750 Hz
 * tone (held while transmitting), every other key is dropped. PTT and
 * MONI are not keypad keys here and keep working.
 *
 * @return true when the key was used or dropped.
 */
static bool _ui_lockedKeys(kbd_msg_t msg, bool *sync_rtx)
{
    if (msg.long_press && msg.keys == KEY_STAR)
    {
        _ui_toggleLock();
        return true;
    }
    if (msg.keys == KEY_HASH && dual_watch_focus_channel()->mode == OPMODE_FM)
    {
        if (!state.tone_enabled)
        {
            state.tone_enabled = true;
            *sync_rtx = true;
        }
    }
    return true;
}

/* MONI + 0: copy the focus VFO onto the other one. */
static void _ui_copyVfo(bool *sync_rtx)
{
    channel_t *fch = dual_watch_focus_channel();
    /* state.channel is the side the receiver is on (dw_side_b). */
    bool from_b = (fch == &state.channel) ? state.dw_side_b
                                          : !state.dw_side_b;

    if (fch == &state.channel)
        state.dw_channel = state.channel;
    else
        state.channel = state.dw_channel;
    nvm_writeDwChannelData(&state.dw_channel);
    *sync_rtx = true;
    _ui_mainNotice(from_b ? "B copied to A" : "A copied to B");
}

static void _ui_rangesOpen(void);

#ifdef UI_APPS
/* Leave an app: the receiver goes back to the channel. */
static void _ui_appStop(bool *sync_rtx)
{
    state.app_opmode = OPMODE_NONE;
    state.app_rx_offset = 0;
    *sync_rtx = true;
}

#ifdef CONFIG_APPS
/* A loadable app: Esc leaves, the other keys are the app's. */
static void _ui_appRunEvent(kbd_msg_t msg, bool *sync_rtx)
{
    int32_t off;

    if (msg.keys & KEY_ESC)
    {
        app_host_exit();
        _ui_appStop(sync_rtx);
        state.ui_screen = MENU_APPS;
        ui_appsRefresh();
        return;
    }
    app_host_key(msg.keys, msg.long_press);
    if (app_host_takeOffset(&off) && off != state.app_rx_offset)
    {
        state.app_rx_offset = off;
        *sync_rtx = true;
    }
}
#endif

#ifdef CONFIG_C62_CODEPLUG_LINK
/*
 * A link the host woke (no key pressed) shows the PC link screen by
 * itself and gives back the screen it covered when it ends.
 */
static bool cpl_woken_shown;
static uint8_t cpl_back_screen;

static void _ui_codeplugWoken(void)
{
    bool woken = c62_codeplug_link_woken();

    if (woken && !cpl_woken_shown)
    {
        cpl_woken_shown = true;
        cpl_back_screen = state.ui_screen;
        ui_state.edit_mode = false;
        state.ui_screen = APP_CODEPLUG;
        redraw_needed = true;
    }
    else if (!woken && cpl_woken_shown)
    {
        cpl_woken_shown = false;
        if (state.ui_screen == APP_CODEPLUG)
            state.ui_screen = cpl_back_screen;
        redraw_needed = true;
    }
}

/* PC link: CHIRP / scripts talk on the cable; Esc leaves. */
static void _ui_codeplugEvent(kbd_msg_t msg, bool *sync_rtx)
{
    c62_codeplug_link_poll();
    if (msg.keys & KEY_ESC)
    {
        c62_codeplug_link_stop();
        if (cpl_woken_shown)
        {
            cpl_woken_shown = false;
            state.ui_screen = cpl_back_screen;
            return;
        }
        _ui_appStop(sync_rtx);
        state.ui_screen = MENU_APPS;
    }
}
#endif

static void _ui_menuAppsEvent(kbd_msg_t msg, bool *sync_rtx)
{
    uint8_t count = ui_appsCount();

    if (msg.keys & (KEY_UP | KNOB_LEFT))
        _ui_menuUp(count);
    else if (msg.keys & (KEY_DOWN | KNOB_RIGHT))
        _ui_menuDown(count);
    else if (msg.keys & KEY_ESC)
        _ui_menuBack(MENU_TOP);
    else if (msg.keys & KEY_ENTER)
    {
        int slot = ui_appsSlot(ui_state.menu_selected);

#ifdef CONFIG_APPS
        if (slot >= 0)
        {
            if (!app_host_launch((uint8_t) slot))
            {
                /* The app screen says why (app_host_error()). */
                state.ui_screen = APP_RUN;
                return;
            }
            state.app_opmode = (app_host_flags() & OAPP_F_RX)
                               ? OPMODE_APP : OPMODE_NONE;
            state.app_rx_offset = 0;
            /* Menus close the PTT gate; an app that sends needs it off. */
            if (app_host_flags() & OAPP_F_TX)
                state.pttDisable = false;
            state.ui_screen = APP_RUN;
            *sync_rtx = true;
            return;
        }
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
        if (slot == UI_APPS_PC_LINK)
        {
            state.app_opmode = OPMODE_NONE;
            state.app_rx_offset = 0;
            c62_codeplug_link_start();
            state.ui_screen = APP_CODEPLUG;
            *sync_rtx = true;
        }
#endif
        (void) slot;
    }
}
#endif

/*
 * Menu > Scan: start, and the settings. Up/Down/knob change the value
 * while editing (OK), as in the other settings pages.
 */
static void _ui_menuScanEvent(kbd_msg_t msg, bool *sync_rtx)
{
    bool up = (msg.keys & (KEY_UP | KNOB_LEFT)) != 0;
    bool down = (msg.keys & (KEY_DOWN | KNOB_RIGHT)) != 0;

    if (ui_state.edit_mode)
    {
        if (msg.keys & (KEY_ENTER | KEY_ESC))
        {
            ui_state.edit_mode = false;
            return;
        }
        if (!up && !down)
            return;
        switch (ui_state.menu_selected)
        {
            case SC_STOP_ON:
                state.settings.scan_carrier = !state.settings.scan_carrier;
                break;
            case SC_RESUME:
                state.settings.scan_resume = (uint8_t)
                    ((state.settings.scan_resume + (up ? 2 : 1)) % 3);
                break;
            case SC_RANGE:
                /* None, then the ranges of Menu > Scan > Ranges. */
                state.scan_ranges.def =
                    scan_ranges_cycle(&state.scan_ranges,
                                      state.scan_ranges.def, down);
                nvm_writeScanRanges(&state.scan_ranges);
                break;
            default:
                break;
        }
        return;
    }

    if (up)
        _ui_menuUp(SC_COUNT);
    else if (down)
        _ui_menuDown(SC_COUNT);
    else if (msg.keys & KEY_ESC)
        _ui_menuBack(MENU_TOP);
    else if (msg.keys & KEY_ENTER)
    {
        if (ui_state.menu_selected == SC_RANGES)
        {
            _ui_rangesOpen();
            return;
        }
        if (ui_state.menu_selected != SC_START)
        {
            ui_state.edit_mode = true;
            return;
        }
        /* Back to the main screen, scanning from its channel. */
        ui_state.menu_selected = 0;
        state.ui_screen = ui_state.last_main_state;
        if (state.ui_screen != MAIN_VFO && state.ui_screen != MAIN_MEM)
            state.ui_screen = state.channel_is_mem ? MAIN_MEM : MAIN_VFO;
        if (_ui_scanStart(sync_rtx))
            state.pttDisable = false;
    }
}

/* What the spectrum started from, for Esc and 5. */
static freq_t  spec_orig_rx;
static freq_t  spec_orig_tx;
static freq_t  spec_orig_step;
static uint8_t spec_orig_bins;

/* Spectrum of the memory channels: the list is mem_list (mem_list.c). */
static uint16_t spec_orig_pos;

static const uint8_t spec_ranges[] = { 80, 60, 40, 20 };

static bool _ui_channelValidConst(const channel_t *ch)
{
    return _ui_freq_check_limits(ch->rx_frequency) &&
           _ui_freq_check_limits(ch->tx_frequency);
}

/*
 * Columns of the memory spectrum, centred on spec_mem_pos and wrapping
 * around the list. With fewer channels than columns each channel shows
 * once; an even count gets an empty column on the left so the centre
 * stays in the middle.
 */
static uint8_t _ui_specMemColumns(freq_t *cols)
{
    uint16_t total = ui_state.spec_mem_count;
    uint8_t n = spectrum_bins_sanitize(state.settings.spectrum_bins);
    int mid;

    if (total < n)
        n = (uint8_t)((total % 2) ? total : total + 1);
    mid = n / 2;
    for (int i = 0; i < n; i++)
    {
        int off = i - mid;
        int at;

        if (total < (uint16_t)n && i == 0 && (total % 2) == 0)
        {
            cols[i] = 0;
            continue;
        }
        at = ((int)ui_state.spec_mem_pos + off) % (int)total;
        if (at < 0)
            at += total;
        cols[i] = mem_list.freq[at];
    }
    return n;
}

static void _ui_specMemName(void)
{
    channel_t ch;

    ui_state.spec_mem_name[0] = '\0';
    if (mem_list_read(&mem_list, ui_state.spec_mem_pos, &ch) == 0)
        sniprintf(ui_state.spec_mem_name, sizeof(ui_state.spec_mem_name),
                  "%s", ch.name);
}

/* Squelch bar level kept in the settings, in dBm. */
static int16_t _ui_specSqlLevel(void)
{
    int16_t v = state.settings.specSql;

    if (v < SPECTRUM_FLOOR_DBM || v > SPECTRUM_CEIL_DBM)
        v = SPECTRUM_SQL_DEFAULT_DBM;
    return v;
}

/* Give the sweep the squelch bar of the settings, after every start. */
static void _ui_specSqlApply(void)
{
    spectrum_set_sql(state.settings.specSqlOn ? _ui_specSqlLevel() : 0);
}

/* Move the squelch bar by some dB, within the bar scale. */
static void _ui_specSqlMove(int db)
{
    int v = _ui_specSqlLevel() + db;

    if (v < SPECTRUM_FLOOR_DBM)
        v = SPECTRUM_FLOOR_DBM;
    if (v > SPECTRUM_CEIL_DBM)
        v = SPECTRUM_CEIL_DBM;
    state.settings.specSql = (int8_t)v;
    state.settings.specSqlOn = 1;
    _ui_specSqlApply();
}

/*
 * Mode of each column of the memory spectrum, as _ui_specMemColumns
 * lays them out: the squelch bar listens to each channel in its mode.
 */
static void _ui_specMemModes(const freq_t *cols, uint8_t n)
{
    static uint8_t modes[SPECTRUM_BINS_MAX];
    uint16_t total = ui_state.spec_mem_count;
    int mid = n / 2;

    for (int i = 0; i < n; i++)
    {
        int at;

        modes[i] = OPMODE_FM;
        if (cols[i] == 0 || total == 0)
            continue;
        at = ((int)ui_state.spec_mem_pos + i - mid) % (int)total;
        if (at < 0)
            at += total;
        modes[i] = mem_list.mode[at];
    }
    spectrum_set_list_modes(modes, n);
}

/* Show the list from scratch (shift 0x7fff) or moved by a few columns. */
static void _ui_specMemShow(bool start, int shift)
{
    static freq_t cols[SPECTRUM_BINS_MAX];
    uint8_t n = _ui_specMemColumns(cols);

    if (start)
    {
        spectrum_start_list(cols, n);
        spectrum_set_list_wide(true);
        _ui_specSqlApply();
    }
    else
        spectrum_set_list(cols, n, shift);
    _ui_specMemModes(cols, n);
    _ui_specMemName();
}

/* Move the centre of the memory spectrum, wrapping around the list. */
static void _ui_specMemMove(int k)
{
    uint16_t total = ui_state.spec_mem_count;
    int at;

    if (total == 0 || k == 0)
        return;
    at = ((int)ui_state.spec_mem_pos + k) % (int)total;
    if (at < 0)
        at += total;
    ui_state.spec_mem_pos = (uint16_t)at;
    spectrum_set_listen_mode(mem_list.mode[ui_state.spec_mem_pos]);
    _ui_specMemShow(false, k);
}

static void _ui_numCancel(void);

static void _ui_enterSpectrum(void)
{
    _ui_numCancel();
    channel_t *ch = dual_watch_focus_channel();
    channel_t *dst = _ui_spectrum_vfo();
    freq_t step = freq_steps[state.step_index];

    if (state.ui_screen == MAIN_VFO || state.ui_screen == MAIN_MEM)
        ui_state.last_main_state = state.ui_screen;
    key5_armed = false;
    spec_fkey = 0;
    spec_fkey_long = false;
    spec_star_armed = false;
    ui_state.spec_sql_edit = false;
    ui_state.spec_range_db = spec_ranges[0];
    ui_state.spec_mem = false;
    spec_orig_rx = dst->rx_frequency;
    spec_orig_tx = dst->tx_frequency;
    spec_orig_step = step;
    spec_orig_bins = state.settings.spectrum_bins;
    /* HOLD listens in the mode of the VFO (AM, SSB or FM). */
    spectrum_set_listen_mode(ch->mode);

    /* From a memory channel: one column per channel of the list. */
    if (_ui_focusIsMem())
    {
        uint16_t pos;
        uint16_t bank;
        bool in_bank = _ui_focusBank(&bank);
        uint16_t n = mem_list_build(&mem_list, in_bank, bank,
                                    _ui_focusMemIndex(), &pos,
                                    _ui_channelValidConst);

        if (n > 0)
        {
            ui_state.spec_mem = true;
            ui_state.spec_mem_count = n;
            ui_state.spec_mem_pos = pos;
            spec_orig_pos = pos;
            spectrum_set_listen_mode(mem_list.mode[pos]);
            _ui_specMemShow(true, 0);
            state.ui_screen = MAIN_SPECTRUM;
            return;
        }
    }
    /* Every memory channel, to name the frequencies the VFO shows. */
    if (!scan_is_on())
        mem_list_all(&mem_list);
    _ui_spectrumNamesReset();
    spectrum_start(ch->rx_frequency, step, state.settings.spectrum_bins);
    _ui_specSqlApply();
    state.ui_screen = MAIN_SPECTRUM;
}

/*
 * Move the spectrum centre by a signed number of analyser steps. A jump
 * stops at the last frequency where both RX and the TX offset stay
 * inside the limits, so a long jump near a band edge lands on the edge.
 */
static void _ui_spectrum_nudge(int steps)
{
    channel_t *dst = _ui_spectrum_vfo();
    freq_t step = spectrum_get_step();
    freq_t center = spectrum_get_center();
    freq_t next = center;
    freq_t tx = dst->tx_frequency;
    int count = (steps < 0) ? -steps : steps;

    if (step == 0 || center == 0 || steps == 0)
        return;

    for (int i = 0; i < count; i++)
    {
        freq_t cand;
        int64_t tx64;
        int32_t delta = freq_step_delta(step, next, steps);

        if (steps < 0 && next < step)
            break;
        if (steps > 0 && next > UINT32_MAX - step)
            break;
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
        cand = freq_rx_step(next, delta, state.settings.extendedRx);
#else
        cand = (freq_t)((int64_t)next + delta);
#endif
        if (!_ui_freq_check_limits(cand))
            break;

        tx64 = (int64_t)cand + (int64_t)dst->tx_frequency -
               (int64_t)dst->rx_frequency;
        if (tx64 < 0 || tx64 > 0xffffffffLL)
            break;
        if (!_ui_freq_check_limits((freq_t)tx64))
            break;
        next = cand;
        tx = (freq_t)tx64;
    }
    if (next == center)
        return;

    {
        freq_t prev = dst->rx_frequency;

        dst->rx_frequency = next;
        dst->tx_frequency = tx;
        _ui_airband_entered(dst, prev, false);
    }
    if (dst == &state.channel)
        state.vfo_channel = state.channel;
    else if (dst == &state.dw_channel)
        state.dw_vfo_channel = state.dw_channel;
    spectrum_set_center(next);
}

/* Long-press jump of P1/P2 in the spectrum, in analyser steps. */
static int _ui_spectrum_jump(void)
{
    uint8_t n = state.settings.spectrum_jump;

    if (n < SPECTRUM_JUMP_MIN || n > SPECTRUM_JUMP_MAX)
        n = SPECTRUM_JUMP_DEFAULT;
    return n;
}

/*
 * The analyser step is not the VFO step. After P1/P2 the tuned
 * frequency sits on the analyser grid; put it back on the step
 * stored in the settings, choosing the nearest allowed frequency.
 */
static void _ui_snap_settings_step(channel_t *dst)
{
    freq_t step = freq_steps[state.step_index];
    freq_t rx;
    freq_t snapped;
    int64_t delta;
    int64_t tx64;

    if (dst == NULL || step < 2)
        return;

    rx = dst->rx_frequency;
    snapped = freq_step_snap(step, rx);
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    if (!freq_rx_allowed(snapped, state.settings.extendedRx)) {
        freq_t up = freq_rx_step(snapped, freq_step_delta(step, snapped, 1),
                                 state.settings.extendedRx);
        freq_t down = (snapped > step)
                          ? freq_rx_step(snapped,
                                         freq_step_delta(step, snapped, -1),
                                         state.settings.extendedRx)
                          : snapped;
        uint32_t du = (up > rx) ? (up - rx) : (rx - up);
        uint32_t dd = (down > rx) ? (down - rx) : (rx - down);

        snapped = (du < dd) ? up : down;
    }
#endif
    if (!_ui_freq_check_limits(snapped))
        return;

    delta = (int64_t)snapped - (int64_t)rx;
    tx64 = (int64_t)dst->tx_frequency + delta;
    if (tx64 < 0 || tx64 > 0xffffffffLL)
        return;
    if (!_ui_freq_check_limits((freq_t)tx64))
        return;

    dst->rx_frequency = snapped;
    dst->tx_frequency = (freq_t)tx64;
    if (dst == &state.channel)
        state.vfo_channel = state.channel;
    else if (dst == &state.dw_channel)
        state.dw_vfo_channel = state.dw_channel;
}

/* Put the followed VFO back on a frequency pair. */
static void _ui_spectrum_setVfo(freq_t rx, freq_t tx)
{
    channel_t *dst = _ui_spectrum_vfo();

    dst->rx_frequency = rx;
    dst->tx_frequency = tx;
    if (dst == &state.channel)
        state.vfo_channel = state.channel;
    else if (dst == &state.dw_channel)
        state.dw_vfo_channel = state.dw_channel;
}

/*
 * Leave the spectrum. keep: Menu/OK, the VFO stays on the centre (or
 * the memory channel at the centre is selected); else Esc, back to
 * where the spectrum started.
 */
static void _ui_leaveSpectrum(bool *sync_rtx, bool keep)
{
    uint8_t back = ui_state.last_main_state;

    if (back != MAIN_VFO && back != MAIN_MEM)
        back = MAIN_VFO;
    ui_state.spec_sql_edit = false;
    spectrum_stop();
    if (ui_state.spec_mem)
    {
        if (keep)
            _ui_fsm_loadChannel((int16_t)mem_list.sel[ui_state.spec_mem_pos],
                                sync_rtx);
        ui_state.spec_mem = false;
    }
    else if (keep)
        _ui_snap_settings_step(_ui_spectrum_vfo());
    else
        _ui_spectrum_setVfo(spec_orig_rx, spec_orig_tx);
    state.ui_screen = back;
    state.pttDisable = false;
    *sync_rtx = true;
}

/* 5: undo everything done since the spectrum started. */
static void _ui_resetSpectrum(void)
{
    ui_state.spec_range_db = spec_ranges[0];
    state.settings.spectrum_bins = spec_orig_bins;
    spec_fkey = 0;
    spec_fkey_long = false;
    if (ui_state.spec_mem)
    {
        ui_state.spec_mem_pos = spec_orig_pos;
        spectrum_set_listen_mode(mem_list.mode[spec_orig_pos]);
        _ui_specMemShow(true, 0);
        return;
    }
    _ui_spectrum_setVfo(spec_orig_rx, spec_orig_tx);
    spectrum_start(spec_orig_rx, spec_orig_step, spec_orig_bins);
    _ui_specSqlApply();
}

/* P1/P2: fewer or more columns, kept in the settings. */
static void _ui_spectrumColumns(bool more)
{
    state.settings.spectrum_bins =
        spectrum_bins_next(state.settings.spectrum_bins, more);
    if (ui_state.spec_mem)
        _ui_specMemShow(false, 0x7fff);
    else
        spectrum_set_bins(state.settings.spectrum_bins);
}

/* 1/3, arrows, knob: one column; 4/6: the jump. */
static void _ui_spectrumMove(int cols)
{
    if (ui_state.spec_mem)
        _ui_specMemMove(cols);
    else
        _ui_spectrum_nudge(cols);
}

/* 0 and the menu: spectrum, waterfall, both, kept in the settings. */
/* A short notice, on any screen. */
static void _ui_notice(const char *text)
{
    sniprintf(num_bubble, sizeof(num_bubble), "%s", text);
    num_bubble_end = getTick() + NUM_BUBBLE_MS;
}

/* The VFO the operator works on, A or B. */
static bool _ui_focusSideB(void)
{
    return state.settings.dual_watch ? state.dw_focus_b : state.dw_side_b;
}

/**
 * Reverse or mono of the focused VFO, on or off (core/freq_dir.h).
 *
 * @return NULL when done, else why it cannot be.
 */
static const char *_ui_freqDirToggle(freqDir_t dir, bool *sync_rtx)
{
    channel_t *ch = dual_watch_focus_channel();
    bool side_b = _ui_focusSideB();

    if (platform_getPttStatus())
        return "Transmitting";
    if (freq_dir_get(side_b) == dir)
        dir = FREQ_DIR_NORMAL;
    if (dir == FREQ_DIR_REVERSE && !_ui_freq_check_limits(ch->tx_frequency))
        return "No RX on TX freq";
    if (!freq_dir_set(side_b, dir, ch,
                      _ui_focusIsMem() ? (int)_ui_focusMemIndex()
                                       : FREQ_DIR_VFO))
        return "TX = RX";
    *sync_rtx = true;
    return NULL;
}

/*
 * Close call (core/close_call.h). The search and the receiver run while
 * the screen, or the channel list opened from it, is there.
 */
static ccBand_t cc_band;        /* kept until the radio is switched off */

static void _ui_enterCloseCall(void)
{
    if (scan_is_on())
    {
        _ui_notice("Scan is on");
        return;
    }
    if (platform_getPttStatus())
        return;
    _ui_numCancel();
    if (state.ui_screen == MAIN_VFO || state.ui_screen == MAIN_MEM)
        ui_state.last_main_state = state.ui_screen;
    close_call_start(cc_band);
    state.ui_screen = MAIN_CLOSE_CALL;
}

/* Channel of a capture, in the mode Auto heard, else in Auto. */
static channel_t _ui_closeCallChannel(freq_t freq)
{
    channel_t *fch = _ui_spectrum_vfo();
    channel_t ch = cps_getDefaultChannel();

    ch.rx_frequency = freq;
    ch.tx_frequency = freq;
    ch.power = fch->power;
    ch.bandwidth = (fch->bandwidth == BW_25) ? BW_25 : BW_12_5;
#ifdef CONFIG_DVAUTO
    ch.mode = OPMODE_AUTO;
    dv_link_auto_apply(&ch);
#endif
    return ch;
}

/* Out of the search on the VFO of the focused side, on that capture. */
static void _ui_closeCallKeep(freq_t freq, bool *sync_rtx)
{
    channel_t ch = _ui_closeCallChannel(freq);

    if (dual_watch_focus_channel() == &state.dw_channel)
    {
        state.dw_vfo_channel = ch;
    }
    else
    {
        state.vfo_channel = ch;
    }
    _ui_restoreFocusVfo(sync_rtx);
    freq_dir_set(_ui_focusSideB(), FREQ_DIR_NORMAL,
                 dual_watch_focus_channel(), FREQ_DIR_VFO);
    state.ui_screen = MAIN_VFO;
    state.tuner_mode = VFO;
}

/* The channel list, on the first free channel: nothing is written yet. */
static void _ui_closeCallSave(freq_t freq)
{
    uint16_t n = _ui_listCount(MENU_CHANNEL);
    channel_t used;
    uint16_t at = 0;

    while (at < n && cps_readChannel(&used, at) == 0)
        at++;
    if (at >= n)
    {
        _ui_notice("No free channel");
        return;
    }
    cc_channel = _ui_closeCallChannel(freq);
    ui_state.menu_selected = at;
    menu_pos_set = true;
    state.ui_screen = MENU_CHANNEL;
}

static void _ui_closeCallEvent(kbd_msg_t msg, bool *sync_rtx)
{
    static ccView_t v;
    int at;

    if (msg.keys == 0 || msg.long_press)
        return;
    close_call_view(&v);
    at = cc_list_find(&v.list, v.heard);

    if (msg.keys & KEY_ESC)
        state.ui_screen = (ui_state.last_main_state == MAIN_MEM) ? MAIN_MEM
                                                                 : MAIN_VFO;
    else if (msg.keys & KEY_0)
    {
        cc_band = (ccBand_t)((cc_band + 1) % CC_BAND_COUNT);
        close_call_set_band(cc_band);
    }
    else if (msg.keys & KEY_HASH)
        close_call_next();
    else if (msg.keys & (KEY_UP | KNOB_LEFT | KEY_DOWN | KNOB_RIGHT))
    {
        if (v.list.n == 0)
            return;
        if (msg.keys & (KEY_UP | KNOB_LEFT))
            at = (at > 0) ? at - 1 : v.list.n - 1;
        else
            at = (at + 1) % v.list.n;
        close_call_listen(v.list.hit[at].freq);
    }
    else if (msg.keys & (KEY_ENTER | KEY_STAR))
    {
        /* Still searching: nothing was heard to keep */
        if (v.heard == 0)
            _ui_notice("Nothing found yet");
        else if (msg.keys & KEY_ENTER)
            _ui_closeCallKeep(v.heard, sync_rtx);
        else
            _ui_closeCallSave(v.heard);
    }
}

/* Any other screen than its own ends the close call. */
static void _ui_closeCallGuard(bool *sync_rtx)
{
    if (!close_call_is_active())
        return;
    switch (state.ui_screen)
    {
        case MAIN_CLOSE_CALL:
        case MENU_CHANNEL:
        case MENU_CHANNEL_SAVE:
        case MENU_CHANNEL_DELETE:
            return;
        default:
            break;
    }
    close_call_stop();
    if (state.ui_screen == MAIN_VFO || state.ui_screen == MAIN_MEM)
        state.pttDisable = false;
    *sync_rtx = true;
}

static void _ui_spectrumView(bool next)
{
    uint8_t v = state.settings.spectrum_view;

    if (v >= SPEC_VIEW_COUNT)
        v = SPEC_VIEW_SPECTRUM;
    if (next)
        v = (uint8_t)((v + 1) % SPEC_VIEW_COUNT);
    else
        v = (uint8_t)((v + SPEC_VIEW_COUNT - 1) % SPEC_VIEW_COUNT);
    state.settings.spectrum_view = v;
}

/* 2: taller bars (smaller range), 8: back towards the full scale. */
static void _ui_spectrumRange(bool taller)
{
    uint8_t i = 0;
    const uint8_t n = sizeof(spec_ranges) / sizeof(spec_ranges[0]);

    while (i < n && spec_ranges[i] != ui_state.spec_range_db)
        i++;
    if (i >= n)
        i = 0;
    if (taller && i + 1 < n)
        i++;
    else if (!taller && i > 0)
        i--;
    ui_state.spec_range_db = spec_ranges[i];
}

/*
 * Header from the menu: the opposite of what is shown, and from now on
 * the setting wins over the style.
 */
static void _ui_toggleHeader(void)
{
    state.settings.header_style = ui_headerCompactWanted() ? HEADER_FULL
                                                           : HEADER_COMPACT;
    state.settings.header_set = 1;
}

/* The callsign of the settings is the default identity's callsign. */
static void _ui_identityDefaultCall(const char *call)
{
    identity_t *id = &state.identities.ids[state.identities.def];

    memset(id->callsign, 0, sizeof(id->callsign));
    strncpy(id->callsign, call, sizeof(id->callsign));
    nvm_writeIdentities(&state.identities);
}

#ifdef CONFIG_CONTACTS_DB
/*
 * Menu > Contacts: the list searched by callsign, the contact card and
 * the editor. The state is in ui_contacts (ui_contacts.c draws it). The
 * search and the edited field use the text input of the other editors.
 */
extern bool _ui_lastHeardContact(dbContact_t *c, bool *known);
extern bool _ui_lastHeardShown(void);

static void _ui_contactsResume(void)
{
    _ui_textInputResume(ui_contacts.search);
    ui_contactsRefresh();
    state.ui_screen = MENU_CONTACTS;
}

static void _ui_contactsOpen(void)
{
    memset(&ui_contacts, 0, sizeof(ui_contacts));
    _ui_textInputReset(ui_contacts.search, sizeof(ui_contacts.search));
    ui_contactsRefresh();
    state.ui_screen = MENU_CONTACTS;
}

static void _ui_contactEditStart(const dbContact_t *c, bool is_new,
                                 bool from_main)
{
    ui_contacts.cur = *c;
    ui_contacts.orig = *c;
    ui_contacts.is_new = is_new;
    ui_contacts.from_main = from_main;
    ui_contacts.confirm_delete = false;
    ui_contacts.typing = false;
    ui_contacts.row = is_new && (c->id != 0 || c->call[0] != '\0')
                      ? CED_NAME : CED_CALL;
    state.ui_screen = MENU_CONTACT_EDIT;
}

static void _ui_contactNew(void)
{
    dbContact_t c;

    memset(&c, 0, sizeof(c));
    _ui_contactEditStart(&c, true, false);
}

/* Long OK on the last-heard line: a contact for the station heard. */
static bool _ui_contactFromLastHeard(void)
{
    dbContact_t c;
    bool known = false;

    if (!_ui_lastHeardContact(&c, &known))
        return false;
    _ui_contactEditStart(&c, !known, true);
    return true;
}

static bool _ui_listLongKeys(kbd_msg_t msg);

static void _ui_contactsListEvent(kbd_msg_t msg, bool *f1Handled)
{
    uint32_t rows = 1;
    bool searching = ui_contacts.search[0] != '_';

    if (msg.keys == 0)
        return;
    /* Long Up/Down: 15 rows, repeated while held. */
    if (_ui_listLongKeys(msg))
        return;

    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
    {
        uint32_t step = msg.long_press ? rows : 1;
        ui_contacts.pos = (ui_contacts.pos > step) ? ui_contacts.pos - step
                                                   : 0;
        ui_contactsRefresh();
    }
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
    {
        uint32_t step = msg.long_press ? rows : 1;
        if (ui_contacts.count > 0)
        {
            ui_contacts.pos += step;
            if (ui_contacts.pos >= ui_contacts.count)
                ui_contacts.pos = ui_contacts.count - 1;
        }
        ui_contactsRefresh();
    }
    else if (msg.keys & KEY_ENTER)
    {
        if (!msg.long_press && ui_contacts.count > 0 &&
            contacts_selected(ui_contacts.pos, &ui_contacts.cur))
        {
            ui_contacts.confirm_delete = false;
            state.ui_screen = MENU_CONTACT_CARD;
        }
    }
    else if (msg.keys & KEY_F1)
    {
        *f1Handled = true;
        if (!msg.long_press)
            _ui_contactNew();
    }
    else if (msg.keys & KEY_F2)
    {
        if (searching && !msg.long_press)
        {
            _ui_textInputDel(ui_contacts.search);
            if (ui_contacts.search[0] == '\0')
                _ui_textInputReset(ui_contacts.search,
                                   sizeof(ui_contacts.search));
            ui_contacts.pos = ui_contacts.top = 0;
            ui_contactsRefresh();
        }
    }
    else if (msg.keys & KEY_ESC)
    {
        if (searching)
        {
            _ui_textInputReset(ui_contacts.search,
                               sizeof(ui_contacts.search));
            ui_contacts.pos = ui_contacts.top = 0;
            ui_contactsRefresh();
        }
        else
        {
            state.ui_screen = MENU_TOP;
            ui_state.menu_selected = M_CONTACTS;
        }
    }
    else if (input_isCharPressed(msg) && !msg.long_press)
    {
        _ui_textInputKeypad(ui_contacts.search, CONTACT_CALL_LEN, msg, true);
        ui_contacts.pos = ui_contacts.top = 0;
        ui_contactsRefresh();
    }
}

static void _ui_contactCardEvent(kbd_msg_t msg, bool *f1Handled)
{
    if (msg.keys == 0 || msg.long_press)
        return;

    if (ui_contacts.confirm_delete)
    {
        if (msg.keys & KEY_ENTER)
        {
            ui_contacts.confirm_delete = false;
            if (contacts_delete(&ui_contacts.cur) == 0)
                ui_contactsNotice("Deleted");
            else
                ui_contactsNotice("Not deleted: 96 edits max");
            _ui_contactsResume();
        }
        else if (msg.keys & KEY_ESC)
        {
            ui_contacts.confirm_delete = false;
        }
        return;
    }

    if (msg.keys & KEY_ENTER)
    {
        _ui_contactEditStart(&ui_contacts.cur, false, false);
    }
    else if (msg.keys & KEY_F2)
    {
        ui_contacts.confirm_delete = true;
    }
    else if (msg.keys & KEY_F1)
    {
        *f1Handled = true;
        _ui_contactNew();
    }
    else if (msg.keys & (KEY_UP | KEY_DOWN | KNOB_LEFT | KNOB_RIGHT))
    {
        /* Previous or next contact of the list */
        uint32_t pos = ui_contacts.pos;

        if ((msg.keys & (KEY_UP | KNOB_LEFT)) && pos > 0)
            pos--;
        else if ((msg.keys & (KEY_DOWN | KNOB_RIGHT)) &&
                 pos + 1 < ui_contacts.count)
            pos++;
        if (pos != ui_contacts.pos &&
            contacts_selected(pos, &ui_contacts.cur))
        {
            ui_contacts.pos = pos;
            ui_contactsRefresh();
        }
    }
    else if (msg.keys & KEY_ESC)
    {
        _ui_contactsResume();
    }
}

/* Start typing the selected row of the editor, from its value. */
static void _ui_contactTypeStart(void)
{
    char *b = ui_state.new_channel_name;
    const dbContact_t *c = &ui_contacts.cur;
    const char *v = NULL;

    _ui_textInputReset(b, sizeof(ui_state.new_channel_name));
    switch (ui_contacts.row)
    {
        case CED_CALL:
            v = c->call;
            break;
        case CED_NAME:
            v = c->name;
            break;
        case CED_CITY:
            v = c->city;
            break;
        case CED_ID:
            if (c->id != 0)
                sniprintf(b, sizeof(ui_state.new_channel_name), "%lu",
                          (unsigned long)c->id);
            break;
        default:
            return;
    }
    if (v != NULL && v[0] != '\0')
        sniprintf(b, sizeof(ui_state.new_channel_name), "%s", v);
    if (b[0] != '_')
        _ui_textInputResume(b);
    ui_contacts.typing = true;
}

static uint8_t _ui_contactRowLen(uint8_t row)
{
    switch (row)
    {
        case CED_CALL:
            return CONTACT_CALL_LEN;
        case CED_NAME:
            return CONTACT_NAME_LEN;
        case CED_CITY:
            return CONTACT_CITY_LEN;
        default:
            return 10;
    }
}

static void _ui_contactTypeDone(void)
{
    char *b = ui_state.new_channel_name;
    dbContact_t *c = &ui_contacts.cur;
    const char *v;

    _ui_textInputConfirm(b);
    v = (b[0] == '_') ? "" : b;
    switch (ui_contacts.row)
    {
        case CED_CALL:
            sniprintf(c->call, sizeof(c->call), "%.*s", CONTACT_CALL_LEN, v);
            break;
        case CED_NAME:
            sniprintf(c->name, sizeof(c->name), "%.*s", CONTACT_NAME_LEN, v);
            break;
        case CED_CITY:
            sniprintf(c->city, sizeof(c->city), "%.*s", CONTACT_CITY_LEN, v);
            break;
        case CED_ID:
        {
            unsigned long long id = strtoull(v, NULL, 10);
            c->id = (id > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)id;
            break;
        }
        default:
            break;
    }
    ui_contacts.typing = false;
}

static void _ui_contactEditLeave(void)
{
    ui_contacts.typing = false;
    if (ui_contacts.from_main)
        state.ui_screen = ui_state.last_main_state;
    else if (ui_contacts.is_new)
        _ui_contactsResume();
    else
    {
        ui_contacts.cur = ui_contacts.orig;
        state.ui_screen = MENU_CONTACT_CARD;
    }
}

static void _ui_contactSave(void)
{
    dbContact_t *c = &ui_contacts.cur;

    if (c->id == 0 && c->call[0] == '\0')
    {
        ui_contactsNotice("A callsign or an ID is needed");
        return;
    }
    if (contacts_save(c, ui_contacts.is_new ? NULL : &ui_contacts.orig) != 0)
    {
        ui_contactsNotice("Not saved: 96 edits max");
        return;
    }

    ui_contactsNotice("Saved");
    ui_contacts.orig = *c;
    ui_contacts.is_new = false;
    if (ui_contacts.from_main)
    {
        state.ui_screen = ui_state.last_main_state;
        return;
    }
    ui_contactsRefresh();
    state.ui_screen = MENU_CONTACT_CARD;
}

static void _ui_contactEditEvent(kbd_msg_t msg, bool *f1Handled)
{
    char *b = ui_state.new_channel_name;

    (void)f1Handled;
    if (msg.keys == 0 || _ui_otherLongPress(msg))
        return;

    if (ui_contacts.typing)
    {
        if (msg.keys & KEY_ENTER)
            _ui_contactTypeDone();
        else if (msg.keys & KEY_ESC)
            ui_contacts.typing = false;
        else if (msg.keys & KEY_F2)
            _ui_textInputDel(b);
        else if (ui_contacts.row == CED_ID)
        {
            if (input_isNumberPressed(msg))
                _ui_numInputDigit(b, 10, input_getPressedNumber(msg));
        }
        else if (input_isCharPressed(msg))
            _ui_textInputKeypad(b, _ui_contactRowLen(ui_contacts.row), msg,
                                ui_contacts.row == CED_CALL);
        return;
    }

    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
        ui_contacts.row = (uint8_t)_ui_rowStep(ui_contacts.row, CED_ROWS,
                                               -1);
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
        ui_contacts.row = (uint8_t)_ui_rowStep(ui_contacts.row, CED_ROWS,
                                               1);
    else if (msg.keys & KEY_ENTER)
    {
        switch (ui_contacts.row)
        {
            case CED_MODE:
                ui_contacts.cur.mode =
                    (uint8_t)((ui_contacts.cur.mode + 1) % CONTACT_MODES);
                break;
            case CED_TYPE:
                ui_contacts.cur.flags ^= CONTACT_GROUP;
                break;
            case CED_SAVE:
                _ui_contactSave();
                break;
            default:
                _ui_contactTypeStart();
                break;
        }
    }
    else if (msg.keys & KEY_ESC)
        _ui_contactEditLeave();
}
#endif /* CONFIG_CONTACTS_DB */

#ifdef CONFIG_IDENTITIES
/*
 * Menu > Identities. The default identity is also the radio's own
 * values: the callsign of the settings (M17, start screen), the DMR ID of
 * Settings > DMR. Both stay in step whichever side is edited.
 */
static void _ui_identityMirrorDefault(void)
{
    const identity_t *id = &state.identities.ids[state.identities.def];

    if (id->callsign[0] != '\0' && id->callsign[0] != ' ')
    {
        /* Same size, NUL padded like the settings editor leaves it. */
        size_t len = strnlen(id->callsign, IDENTITY_CALL_LEN);

        while (len > 0 && id->callsign[len - 1] == ' ')
            len--;
        memset(state.settings.callsign, 0, sizeof(state.settings.callsign));
        memcpy(state.settings.callsign, id->callsign, len);
        memset(state.dv.dstar_my, ' ', 8);
        memcpy(state.dv.dstar_my, state.settings.callsign,
               strnlen(state.settings.callsign, 8));
        memset(state.dv.ysf_src, ' ', 10);
        memcpy(state.dv.ysf_src, state.settings.callsign,
               strnlen(state.settings.callsign, 10));
    }
    if (id->dmr_id != 0 && id->dmr_id != state.dmr.my_id)
    {
        state.dmr.my_id = id->dmr_id;
        nvm_writeDmrConfig(&state.dmr);
    }
    if (id->dstar_sfx[0] != '\0')
        memcpy(state.dv.dstar_sfx, id->dstar_sfx, IDENTITY_SFX_LEN);
    nvm_writeDvConfig(&state.dv);
    nvm_writeSettings(&state.settings);
}

/* Memory channels that transmit with identity slot + 1. */
static uint16_t _ui_identityUsers(uint8_t slot)
{
    uint16_t n = 0;
    channel_t ch;

    const uint16_t slots = MEM_CHANNELS;

    for (uint16_t i = 0; i < slots; i++)
    {
        if (cps_readChannel(&ch, i) == 0 && ch.identity == slot + 1)
            n++;
    }
    return n;
}

static void _ui_identitiesOpen(void)
{
    uint8_t count = identity_count(&state.identities);

    ui_ids.confirm_delete = false;
    ui_ids.typing = false;
    ui_ids.notice = NULL;
    if (ui_ids.pos >= count)
        ui_ids.pos = count ? (uint8_t) (count - 1) : 0;
    state.ui_screen = MENU_IDENTITIES;
}

static void _ui_identityEditStart(uint8_t slot, bool is_new)
{
    ui_ids.slot = slot;
    ui_ids.cur = state.identities.ids[slot];
    ui_ids.is_new = is_new;
    ui_ids.row = is_new ? IDE_LABEL : IDE_CALL;
    ui_ids.typing = false;
    ui_ids.confirm_delete = false;
    state.ui_screen = MENU_IDENTITY_EDIT;
}

static void _ui_identityNew(void)
{
    identity_t *id;
    uint8_t slot;

    for (slot = 0; slot < IDENTITY_MAX; slot++)
        if (!state.identities.ids[slot].used)
            break;
    if (slot >= IDENTITY_MAX)
    {
        ui_identitiesNotice("8 identities at most");
        return;
    }

    /* Not used until saved: the editor works on a copy. */
    _ui_identityEditStart(slot, true);
    id = &ui_ids.cur;
    memset(id, 0, sizeof(*id));
    sniprintf(id->label, IDENTITY_LABEL_LEN, "Identity %u", slot + 1);
    memset(id->dstar_sfx, ' ', IDENTITY_SFX_LEN);
}

static void _ui_identityDelete(uint8_t slot, bool *sync_rtx)
{
    channel_t *chs[4] = { &state.channel, &state.vfo_channel,
                          &state.dw_channel, &state.dw_vfo_channel };

    memset(&state.identities.ids[slot], 0, sizeof(identity_t));
    /* A VFO that used it goes back to the default. */
    for (int i = 0; i < 4; i++)
        if (chs[i]->identity == slot + 1)
            chs[i]->identity = 0;
    nvm_writeIdentities(&state.identities);
    if (ui_ids.pos > 0 && ui_ids.pos >= identity_count(&state.identities))
        ui_ids.pos--;
    ui_identitiesNotice("Deleted");
    *sync_rtx = true;
}

static void _ui_identitiesListEvent(kbd_msg_t msg, bool *f1Handled,
                                    bool *sync_rtx)
{
    identityTable_t *t = &state.identities;
    uint8_t count = identity_count(t);
    uint8_t slot = ui_identitySlotAt(t, ui_ids.pos);

    if (msg.keys == 0 || _ui_otherLongPress(msg))
        return;

    if (ui_ids.confirm_delete)
    {
        if ((msg.keys & KEY_ENTER) && slot < IDENTITY_MAX)
            _ui_identityDelete(slot, sync_rtx);
        if (msg.keys & (KEY_ENTER | KEY_ESC))
            ui_ids.confirm_delete = false;
        return;
    }

    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
        ui_ids.pos = (uint8_t) _ui_rowStep(ui_ids.pos, count, -1);
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
        ui_ids.pos = (uint8_t) _ui_rowStep(ui_ids.pos, count, 1);
    else if (msg.keys & KEY_ENTER)
    {
        if (slot < IDENTITY_MAX)
            _ui_identityEditStart(slot, false);
    }
    else if (msg.keys & KEY_HASH)
    {
        if (slot < IDENTITY_MAX && slot != t->def)
        {
            t->def = slot;
            nvm_writeIdentities(t);
            _ui_identityMirrorDefault();
            ui_identitiesNotice("Default identity");
            *sync_rtx = true;
        }
    }
    else if (msg.keys & KEY_F1)
    {
        *f1Handled = true;
        _ui_identityNew();
    }
    else if (msg.keys & KEY_F2)
    {
        uint16_t users;

        if (slot >= IDENTITY_MAX)
            return;
        if (slot == t->def)
        {
            ui_identitiesNotice("Default: cannot delete");
            return;
        }
        users = _ui_identityUsers(slot);
        if (users > 0)
        {
            sniprintf(ui_ids.notice_buf, sizeof(ui_ids.notice_buf),
                      "In use by %u channel%s", users,
                      users > 1 ? "s" : "");
            ui_identitiesNotice(ui_ids.notice_buf);
            return;
        }
        ui_ids.confirm_delete = true;
    }
    else if (msg.keys & KEY_ESC)
    {
        /* Settings > Digital > Identities */
        state.ui_screen = SETTINGS_DIGITAL;
        ui_state.menu_selected = (uint8_t) _ui_dvMenuIndex(DV_KIND_CALL);
    }
}

static void _ui_identityTypeStart(void)
{
    char *b = ui_state.new_channel_name;
    const identity_t *c = &ui_ids.cur;
    size_t sz = sizeof(ui_state.new_channel_name);

    _ui_textInputReset(b, sz);
    switch (ui_ids.row)
    {
        case IDE_LABEL:
            identity_label(c, b, sz);
            break;
        case IDE_CALL:
            sniprintf(b, sz, "%.*s", IDENTITY_CALL_LEN, c->callsign);
            break;
        case IDE_SFX:
            sniprintf(b, sz, "%.*s", IDENTITY_SFX_LEN, c->dstar_sfx);
            break;
        case IDE_DMR:
            if (c->dmr_id)
                sniprintf(b, sz, "%lu", (unsigned long) c->dmr_id);
            break;
        case IDE_NXDN:
            if (c->nxdn_src)
                sniprintf(b, sz, "%u", c->nxdn_src);
            break;
        case IDE_DPMR:
            if (c->dpmr_own)
                sniprintf(b, sz, "%lu", (unsigned long) c->dpmr_own);
            break;
        case IDE_ISSI:
            if (c->tetra_issi)
                sniprintf(b, sz, "%lu", (unsigned long) c->tetra_issi);
            break;
        default:
            return;
    }
    if (b[0] == '\0')
        _ui_textInputReset(b, sz);
    else
        _ui_textInputResume(b);
    ui_ids.typing = true;
}

static uint8_t _ui_identityRowLen(uint8_t row)
{
    switch (row)
    {
        case IDE_LABEL:
            return IDENTITY_LABEL_LEN;
        case IDE_CALL:
            return IDENTITY_CALL_LEN;
        case IDE_SFX:
            return IDENTITY_SFX_LEN;
        case IDE_NXDN:
            return 5;
        default:
            return 8;
    }
}

static bool _ui_identityRowNumeric(uint8_t row)
{
    return row == IDE_DMR || row == IDE_NXDN || row == IDE_DPMR ||
           row == IDE_ISSI;
}

static void _ui_identityTypeDone(void)
{
    char *b = ui_state.new_channel_name;
    identity_t *c = &ui_ids.cur;
    const char *v;
    unsigned long n;

    _ui_textInputConfirm(b);
    v = (b[0] == '_') ? "" : b;
    n = _ui_parseU(v, 0xFFFFFFul);
    switch (ui_ids.row)
    {
        case IDE_LABEL:
            memset(c->label, 0, IDENTITY_LABEL_LEN);
            memcpy(c->label, v, strnlen(v, IDENTITY_LABEL_LEN));
            break;
        case IDE_CALL:
            memset(c->callsign, 0, IDENTITY_CALL_LEN);
            memcpy(c->callsign, v, strnlen(v, IDENTITY_CALL_LEN));
            break;
        case IDE_SFX:
            memset(c->dstar_sfx, ' ', IDENTITY_SFX_LEN);
            memcpy(c->dstar_sfx, v, strnlen(v, IDENTITY_SFX_LEN));
            break;
        case IDE_DMR:
            c->dmr_id = (uint32_t) (n & DMR_ID_MAX);
            break;
        case IDE_NXDN:
            c->nxdn_src = (uint16_t) ((n > 65519u) ? 65519u : n);
            break;
        case IDE_DPMR:
            c->dpmr_own = (uint32_t) n;
            break;
        case IDE_ISSI:
            c->tetra_issi = (uint32_t) n;
            break;
        default:
            break;
    }
    ui_ids.typing = false;
}

static void _ui_identitySave(bool *sync_rtx)
{
    identityTable_t *t = &state.identities;
    identity_t *c = &ui_ids.cur;

    if (c->label[0] == '\0' || c->label[0] == ' ')
    {
        ui_identitiesNotice("A label is needed");
        return;
    }
    /* The default fills the others: it must have a callsign. */
    if (ui_ids.slot == t->def &&
        (c->callsign[0] == '\0' || c->callsign[0] == ' '))
    {
        ui_identitiesNotice("The default needs a callsign");
        return;
    }

    c->used = 1;
    t->ids[ui_ids.slot] = *c;
    nvm_writeIdentities(t);
    if (ui_ids.slot == t->def)
        _ui_identityMirrorDefault();
    ui_ids.pos = ui_identityRowOf(t, ui_ids.slot);
    ui_ids.is_new = false;
    ui_identitiesNotice("Saved");
    *sync_rtx = true;
    state.ui_screen = MENU_IDENTITIES;
}

static void _ui_identityEditEvent(kbd_msg_t msg, bool *sync_rtx)
{
    char *b = ui_state.new_channel_name;

    if (msg.keys == 0 || _ui_otherLongPress(msg))
        return;

    if (ui_ids.typing)
    {
        if (msg.keys & KEY_ENTER)
            _ui_identityTypeDone();
        else if (msg.keys & KEY_ESC)
            ui_ids.typing = false;
        else if (msg.keys & KEY_F2)
            _ui_textInputDel(b);
        else if (_ui_identityRowNumeric(ui_ids.row))
        {
            if (input_isNumberPressed(msg))
                _ui_numInputDigit(b, _ui_identityRowLen(ui_ids.row),
                                  input_getPressedNumber(msg));
        }
        else if (input_isCharPressed(msg))
            _ui_textInputKeypad(b, _ui_identityRowLen(ui_ids.row), msg,
                                ui_ids.row != IDE_LABEL);
        return;
    }

    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
        ui_ids.row = (uint8_t) _ui_rowStep(ui_ids.row, IDE_ROWS, -1);
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
        ui_ids.row = (uint8_t) _ui_rowStep(ui_ids.row, IDE_ROWS, 1);
    else if (msg.keys & KEY_ENTER)
    {
        if (ui_ids.row == IDE_SAVE)
            _ui_identitySave(sync_rtx);
        else
            _ui_identityTypeStart();
    }
    else if (msg.keys & KEY_ESC)
    {
        ui_ids.typing = false;
        state.ui_screen = MENU_IDENTITIES;
    }
}
#endif /* CONFIG_IDENTITIES */

/*
 * Menu > Scan > Ranges: named ranges for the VFO scan. OK edits, #
 * makes the selected one the default (again: None), P1 adds, P2
 * deletes. On the card, OK types the label or a bound (digits as on
 * the VFO, the missing ones being zeros) and cycles the step.
 */
static char rng_typed[16];

static void _ui_rangesOpen(void)
{
    uint8_t count = scan_ranges_count(&state.scan_ranges);

    ui_rng.confirm_delete = false;
    ui_rng.typing = false;
    ui_rng.notice = NULL;
    if (ui_rng.pos >= count)
        ui_rng.pos = count ? (uint8_t)(count - 1) : 0;
    state.ui_screen = MENU_RANGES;
}

static void _ui_rangeEditStart(uint8_t slot, bool is_new)
{
    ui_rng.slot = slot;
    ui_rng.cur = state.scan_ranges.r[slot];
    ui_rng.is_new = is_new;
    ui_rng.row = RGE_LABEL;
    ui_rng.typing = false;
    ui_rng.confirm_delete = false;
    state.ui_screen = MENU_RANGE_EDIT;
}

static void _ui_rangesListEvent(kbd_msg_t msg, bool *f1Handled)
{
    scanRangeTable_t *t = &state.scan_ranges;
    uint8_t count = scan_ranges_count(t);
    uint8_t slot = scan_ranges_slot_at(t, ui_rng.pos);

    if (msg.keys == 0 || _ui_otherLongPress(msg))
        return;

    if (ui_rng.confirm_delete)
    {
        if ((msg.keys & KEY_ENTER) && slot < SCAN_RANGE_MAX)
        {
            memset(&t->r[slot], 0, sizeof(t->r[slot]));
            if (t->def == slot + 1)
                t->def = 0;
            nvm_writeScanRanges(t);
            if (ui_rng.pos > 0 && ui_rng.pos >= scan_ranges_count(t))
                ui_rng.pos--;
            ui_rangesNotice("Deleted");
        }
        if (msg.keys & (KEY_ENTER | KEY_ESC))
            ui_rng.confirm_delete = false;
        return;
    }

    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
        ui_rng.pos = (uint8_t)_ui_rowStep(ui_rng.pos, count, -1);
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
        ui_rng.pos = (uint8_t)_ui_rowStep(ui_rng.pos, count, 1);
    else if (msg.keys & KEY_ENTER)
    {
        if (slot < SCAN_RANGE_MAX)
            _ui_rangeEditStart(slot, false);
    }
    else if (msg.keys & KEY_HASH)
    {
        if (slot < SCAN_RANGE_MAX)
        {
            bool was = (t->def == slot + 1);

            t->def = was ? 0 : (uint8_t)(slot + 1);
            nvm_writeScanRanges(t);
            ui_rangesNotice(was ? "Default: None" : "Default range");
        }
    }
    else if (msg.keys & KEY_F1)
    {
        uint8_t free_slot = scan_ranges_free_slot(t);
        scanRange_t *r = &ui_rng.cur;

        *f1Handled = true;
        if (free_slot >= SCAN_RANGE_MAX)
        {
            ui_rangesNotice("16 ranges at most");
            return;
        }
        _ui_rangeEditStart(free_slot, true);
        memset(r, 0, sizeof(*r));
        sniprintf(r->label, SCAN_RANGE_LABEL_LEN, "Range %u",
                  free_slot + 1);
        /* A start: the band around the VFO, +-1 MHz. */
        r->lo = state.channel.rx_frequency - 1000000u;
        r->hi = state.channel.rx_frequency + 1000000u;
    }
    else if (msg.keys & KEY_F2)
    {
        if (slot < SCAN_RANGE_MAX)
            ui_rng.confirm_delete = true;
    }
    else if (msg.keys & KEY_ESC)
    {
        state.ui_screen = MENU_SCAN;
        ui_state.menu_selected = SC_RANGES;
    }
}

/* "118.----": the digits typed so far, on the VFO entry grid. */
static void _ui_rangeTypedText(void)
{
    uint8_t digits = _ui_freq_digits();
    uint8_t mhz = (uint8_t)(digits - 4);
    uint8_t n = 0;
    uint64_t coef = 100;

    for (uint8_t i = 1; i < digits; i++)
        coef *= 10;
    for (uint8_t i = 1; i <= digits && (size_t)n + 2 < sizeof(rng_typed); i++)
    {
        if (i == mhz + 1)
            rng_typed[n++] = '.';
        if (i <= ui_state.input_position)
            rng_typed[n++] = (char)('0' + (ui_state.new_rx_frequency / coef)
                                          % 10);
        else
            rng_typed[n++] = '-';
        coef /= 10;
    }
    rng_typed[n] = '\0';
}

static void _ui_rangeTypeStart(void)
{
    char *b = ui_state.new_channel_name;
    size_t sz = sizeof(ui_state.new_channel_name);

    switch (ui_rng.row)
    {
        case RGE_LABEL:
            scan_range_label(&ui_rng.cur, b, sz);
            if (b[0] == '\0')
                _ui_textInputReset(b, sz);
            else
                _ui_textInputResume(b);
            break;
        case RGE_LO:
        case RGE_HI:
            ui_state.input_position = 0;
            ui_state.new_rx_frequency = 0;
            _ui_rangeTypedText();
            break;
        case RGE_STEP:
        {
            /* VFO step, then the steps of the VFO. */
            uint32_t s = ui_rng.cur.step;
            size_t i;

            for (i = 0; i < n_freq_steps; i++)
                if (freq_steps[i] == s)
                    break;
            if (s == 0)
                ui_rng.cur.step = freq_steps[0];
            else if (i + 1 < n_freq_steps)
                ui_rng.cur.step = freq_steps[i + 1];
            else
                ui_rng.cur.step = 0;
            return;
        }
        default:
            return;
    }
    ui_rng.typing = true;
}

static void _ui_rangeTypeDone(void)
{
    char *b = ui_state.new_channel_name;
    scanRange_t *c = &ui_rng.cur;

    if (ui_rng.row == RGE_LABEL)
    {
        const char *v;

        _ui_textInputConfirm(b);
        v = (b[0] == '_') ? "" : b;
        memset(c->label, 0, SCAN_RANGE_LABEL_LEN);
        memcpy(c->label, v, strnlen(v, SCAN_RANGE_LABEL_LEN));
    }
    else if (ui_state.input_position > 0)
    {
        if (ui_rng.row == RGE_LO)
            c->lo = ui_state.new_rx_frequency;
        else
            c->hi = ui_state.new_rx_frequency;
    }
    ui_rng.typing = false;
}

static void _ui_rangeSave(void)
{
    scanRange_t *c = &ui_rng.cur;

    if (c->label[0] == '\0' || c->label[0] == ' ')
    {
        ui_rangesNotice("A label is needed");
        return;
    }
    if (c->lo == 0 || c->hi <= c->lo)
    {
        ui_rangesNotice("Low must be below high");
        return;
    }
    c->used = 1;
    state.scan_ranges.r[ui_rng.slot] = *c;
    nvm_writeScanRanges(&state.scan_ranges);
    ui_rng.pos = scan_ranges_row_of(&state.scan_ranges, ui_rng.slot);
    ui_rng.is_new = false;
    ui_rangesNotice("Saved");
    state.ui_screen = MENU_RANGES;
}

static void _ui_rangeEditEvent(kbd_msg_t msg)
{
    char *b = ui_state.new_channel_name;

    if (msg.keys == 0 || _ui_otherLongPress(msg))
        return;

    if (ui_rng.typing)
    {
        if (msg.keys & KEY_ENTER)
            _ui_rangeTypeDone();
        else if (msg.keys & KEY_ESC)
            ui_rng.typing = false;
        else if (ui_rng.row == RGE_LABEL)
        {
            if (msg.keys & KEY_F2)
                _ui_textInputDel(b);
            else if (input_isCharPressed(msg))
                _ui_textInputKeypad(b, SCAN_RANGE_LABEL_LEN, msg, false);
        }
        else if (msg.keys & KEY_F2)
        {
            ui_state.input_position = 0;
            ui_state.new_rx_frequency = 0;
            _ui_rangeTypedText();
        }
        else if (input_isNumberPressed(msg) &&
                 ui_state.input_position < _ui_freq_digits())
        {
            ui_state.input_position++;
            ui_state.new_rx_frequency =
                _ui_freq_add_digit(ui_state.new_rx_frequency,
                                   ui_state.input_position,
                                   input_getPressedNumber(msg));
            _ui_rangeTypedText();
            if (ui_state.input_position >= _ui_freq_digits())
                _ui_rangeTypeDone();
        }
        return;
    }

    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
        ui_rng.row = (uint8_t)_ui_rowStep(ui_rng.row, RGE_ROWS, -1);
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
        ui_rng.row = (uint8_t)_ui_rowStep(ui_rng.row, RGE_ROWS, 1);
    else if (msg.keys & KEY_ENTER)
    {
        if (ui_rng.row == RGE_SAVE)
            _ui_rangeSave();
        else
            _ui_rangeTypeStart();
    }
    else if (msg.keys & KEY_ESC)
    {
        ui_rng.typing = false;
        state.ui_screen = MENU_RANGES;
    }
}

#ifdef UI_OWN_BANKS
/*
 * Banks made on the radio. Menu > Banks: OK uses the bank (as before),
 * # edits it, P1 adds one, P2 deletes it. The card: label, then the
 * channels, ticked in a list of the memory channels. The channel editor
 * ticks the banks of a channel in the same way.
 */
static void _ui_bankEditStart(uint8_t slot, bool is_new)
{
    ui_bnk.slot = slot;
    ui_bnk.cur = state.scan_banks.b[slot];
    ui_bnk.is_new = is_new;
    ui_bnk.row = is_new ? BKE_LABEL : BKE_CHANNELS;
    ui_bnk.typing = false;
    ui_bnk.confirm_delete = false;
    if (is_new)
    {
        memset(&ui_bnk.cur, 0, sizeof(ui_bnk.cur));
        sniprintf(ui_bnk.cur.label, SCAN_BANK_LABEL_LEN, "Bank %u",
                  slot + 1);
        ui_bnk.cur.used = 1;    /* in the table once saved */
    }
    state.ui_screen = MENU_BANK_EDIT;
}

static void _ui_bankDelete(uint8_t pos)
{
    uint8_t slot = scan_banks_slot_at(&state.scan_banks, pos);
    bankKeep_t keep[2];

    if (slot >= SCAN_BANK_MAX)
        return;
    _ui_banksKeep(keep);
    memset(&state.scan_banks.b[slot], 0, sizeof(state.scan_banks.b[slot]));
    nvm_writeScanBanks(&state.scan_banks);
    _ui_banksBack(keep);
    if (ui_state.menu_selected > scan_banks_count(&state.scan_banks))
        ui_state.menu_selected--;
    ui_banksNotice("Deleted");
}

static bool _ui_banksMenuKeys(kbd_msg_t msg, bool *f1Handled)
{
    uint8_t sel = ui_state.menu_selected;

    if (ui_bnk.confirm_delete)
    {
        if (msg.keys == 0 || msg.long_press)
            return true;
        if ((msg.keys & KEY_ENTER) && sel > 0)
            _ui_bankDelete((uint8_t)(sel - 1));
        if (msg.keys & (KEY_ENTER | KEY_ESC))
            ui_bnk.confirm_delete = false;
        return true;
    }
    if (msg.keys == 0 || msg.long_press)
        return false;
    if (msg.keys & KEY_F1)
    {
        uint8_t slot = scan_banks_free_slot(&state.scan_banks);

        *f1Handled = true;
        if (slot >= SCAN_BANK_MAX)
            ui_banksNotice("32 banks at most");
        else
            _ui_bankEditStart(slot, true);
        return true;
    }
    if ((msg.keys & (KEY_HASH | KEY_F2)) && sel > 0)
    {
        uint8_t slot = scan_banks_slot_at(&state.scan_banks,
                                          (uint8_t)(sel - 1));

        if (slot >= SCAN_BANK_MAX)
            return true;
        if (msg.keys & KEY_HASH)
            _ui_bankEditStart(slot, false);
        else
            ui_bnk.confirm_delete = true;
        return true;
    }
    return false;
}

static void _ui_bankChannelsOpen(void)
{
    ui_bnk.chk_n = 0;
    for (uint16_t i = 0; i < MEM_CHANNELS; i++)
        if (cps_channelExists(i))
            ui_bnk.chk_ch[ui_bnk.chk_n++] = i;
    ui_bnk.chk_pos = 0;
    state.ui_screen = MENU_BANK_CHANNELS;
}

static void _ui_bankSave(void)
{
    scanBank_t *c = &ui_bnk.cur;
    bankKeep_t keep[2];

    if (c->label[0] == '\0' || c->label[0] == ' ')
    {
        ui_banksNotice("A label is needed");
        return;
    }
    c->used = 1;
    _ui_banksKeep(keep);
    state.scan_banks.b[ui_bnk.slot] = *c;
    _ui_banksBack(keep);
    nvm_writeScanBanks(&state.scan_banks);
    ui_bnk.is_new = false;
    ui_banksNotice("Saved");
    state.ui_screen = MENU_BANK;
    ui_state.menu_selected =
        (uint8_t)(scan_banks_row_of(&state.scan_banks, ui_bnk.slot) + 1);
}

static void _ui_bankEditEvent(kbd_msg_t msg)
{
    char *b = ui_state.new_channel_name;

    if (msg.keys == 0 || _ui_otherLongPress(msg))
        return;

    if (ui_bnk.typing)
    {
        if (msg.keys & KEY_ENTER)
        {
            const char *v;

            _ui_textInputConfirm(b);
            v = (b[0] == '_') ? "" : b;
            memset(ui_bnk.cur.label, 0, SCAN_BANK_LABEL_LEN);
            memcpy(ui_bnk.cur.label, v, strnlen(v, SCAN_BANK_LABEL_LEN));
            ui_bnk.typing = false;
        }
        else if (msg.keys & KEY_ESC)
            ui_bnk.typing = false;
        else if (msg.keys & KEY_F2)
            _ui_textInputDel(b);
        else if (input_isCharPressed(msg))
            _ui_textInputKeypad(b, SCAN_BANK_LABEL_LEN, msg, false);
        return;
    }

    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
        ui_bnk.row = (uint8_t)_ui_rowStep(ui_bnk.row, BKE_ROWS, -1);
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
        ui_bnk.row = (uint8_t)_ui_rowStep(ui_bnk.row, BKE_ROWS, 1);
    else if (msg.keys & KEY_ENTER)
    {
        if (ui_bnk.row == BKE_SAVE)
            _ui_bankSave();
        else if (ui_bnk.row == BKE_CHANNELS)
            _ui_bankChannelsOpen();
        else if (ui_bnk.row == BKE_ROAM)
            scan_bank_set_roam(&ui_bnk.cur,
                scan_bank_roam_next(scan_bank_roam(&ui_bnk.cur), 1));
        else if (ui_bnk.row == BKE_WEAK)
            scan_bank_set_weak(&ui_bnk.cur,
                scan_bank_weak_next(scan_bank_weak(&ui_bnk.cur), 1));
        else
        {
            size_t sz = sizeof(ui_state.new_channel_name);

            scan_bank_label(&ui_bnk.cur, b, sz);
            if (b[0] == '\0')
                _ui_textInputReset(b, sz);
            else
                _ui_textInputResume(b);
            ui_bnk.typing = true;
        }
    }
    else if ((msg.keys & (KEY_LEFT | KEY_RIGHT)) &&
             (ui_bnk.row == BKE_ROAM || ui_bnk.row == BKE_WEAK))
    {
        int dir = (msg.keys & KEY_LEFT) ? -1 : 1;

        if (ui_bnk.row == BKE_ROAM)
            scan_bank_set_roam(&ui_bnk.cur,
                scan_bank_roam_next(scan_bank_roam(&ui_bnk.cur), dir));
        else
            scan_bank_set_weak(&ui_bnk.cur,
                scan_bank_weak_next(scan_bank_weak(&ui_bnk.cur), dir));
    }
    else if (msg.keys & KEY_ESC)
    {
        state.ui_screen = MENU_BANK;
        if (!ui_bnk.is_new)
            ui_state.menu_selected = (uint8_t)(scan_banks_row_of(
                                     &state.scan_banks, ui_bnk.slot) + 1);
    }
}

static void _ui_checkMove(kbd_msg_t msg, uint16_t n)
{
    if (n == 0)
        return;
    if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
        ui_bnk.chk_pos = _ui_rowStep(ui_bnk.chk_pos, n, -1);
    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
        ui_bnk.chk_pos = _ui_rowStep(ui_bnk.chk_pos, n, 1);
}

static void _ui_bankChannelsEvent(kbd_msg_t msg)
{
    /* Up/Down held: as in the channel list */
    if (msg.keys == 0 || _ui_listLongKeys(msg))
        return;
    _ui_checkMove(msg, ui_bnk.chk_n);
    if (msg.long_press)
        return;
    if ((msg.keys & KEY_ENTER) && ui_bnk.chk_pos < ui_bnk.chk_n)
    {
        uint16_t ch = ui_bnk.chk_ch[ui_bnk.chk_pos];

        scan_bank_set(&ui_bnk.cur, ch, !scan_bank_has(&ui_bnk.cur, ch));
    }
    else if (msg.keys & KEY_ESC)
    {
        ui_bnk.row = BKE_CHANNELS;
        state.ui_screen = MENU_BANK_EDIT;
    }
}

static void _ui_channelBanksEvent(kbd_msg_t msg)
{
    uint8_t n = scan_banks_count(&state.scan_banks);

    if (msg.keys == 0)
        return;
    _ui_checkMove(msg, n);
    if (msg.long_press)
        return;
    if ((msg.keys & KEY_ENTER) && ui_bnk.chk_pos < n)
    {
        uint8_t slot = scan_banks_slot_at(&state.scan_banks,
                                          (uint8_t)ui_bnk.chk_pos);

        if (slot < SCAN_BANK_MAX)
            ui_bnk.ce_mask ^= 1ul << slot;
    }
    else if (msg.keys & KEY_ESC)
    {
        state.ui_screen = MENU_CHANNEL_EDIT;
        ui_state.menu_selected = ui_bnk.ce_row;
    }
}
#endif /* UI_OWN_BANKS */

/*
 * Menu positions (G). Each list screen keeps its selected row while the
 * menus are open, so going back lands on the row that was left, with
 * the list scrolled to it. Handled once, on every screen change, from
 * the selection before and after the event.
 */
#define UI_SCREEN_SLOTS 96

static uint16_t menu_pos[UI_SCREEN_SLOTS];
static bool    menu_pos_ok[UI_SCREEN_SLOTS];

static bool _ui_isMainScreen(uint8_t s)
{
    return s == MAIN_VFO || s == MAIN_VFO_INPUT || s == MAIN_MEM ||
           s == MODE_VFO || s == MODE_MEM || s == MAIN_SPECTRUM ||
           s == LOW_BAT;
}

static void _ui_menuTransition(uint8_t old, uint16_t old_sel, bool back)
{
    uint8_t now = state.ui_screen;
    bool same = (ui_state.menu_selected == old_sel) && !menu_pos_set;

    menu_pos_set = false;

    if (now == old || now >= UI_SCREEN_SLOTS || old >= UI_SCREEN_SLOTS)
        return;

    /* A screen left with Esc is closed: its position goes. */
    menu_pos[old] = old_sel;
    menu_pos_ok[old] = !back;

    if (_ui_isMainScreen(now))
        return;

    /* Menus opened from a main screen start afresh, at the top. */
    if (_ui_isMainScreen(old))
    {
        memset(menu_pos_ok, 0, sizeof(menu_pos_ok));
        if (same)
            ui_state.menu_selected = 0;
        return;
    }

    /* Editors set their own first field. */
    if (now == MENU_CHANNEL_EDIT || now == MENU_CHANNEL_SAVE ||
        now == MENU_CHANNEL_DELETE)
        return;

    /* An explicit choice of the handler stays; else the saved row. */
    if (same)
        ui_state.menu_selected = menu_pos_ok[now] ? menu_pos[now] : 0;
}

/*
 * Fast moves in long lists (H): a long press on Up/Down jumps 15 rows,
 * again every LIST_REPEAT_MS while the key is held. The other lists go
 * row by row, see _ui_rowRepeat().
 */
#define LIST_JUMP       15
#define LIST_REPEAT_MS  400

static uint32_t  list_rep_key = 0;
static long long list_rep_tick = 0;
static uint8_t   list_rep_screen = 0;

static uint16_t _ui_listCount(uint8_t screen)
{
    uint16_t n = 0;

    switch (screen)
    {
        case MENU_CHANNEL:
        {
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
            n = MEM_CHANNELS;
#else
            channel_t c;

            while (n < 255 && cps_readChannel(&c, n) != -1)
                n++;
#endif
            break;
        }
        case MENU_BANK:
        {
            bankHdr_t b;

            /* Row 0 is "All channels", then the banks. */
            n = 1;
            while (n < 255 && mem_bankHeader(&b, (uint16_t)(n - 1)) != -1)
                n++;
            break;
        }
#ifndef CONFIG_CONTACTS_DB
        case MENU_CONTACTS:
        {
            contact_t c;

            while (n < 255 && cps_readContact(&c, n) != -1)
                n++;
            break;
        }
#endif
#ifdef UI_OWN_BANKS
        case MENU_BANK_CHANNELS:
            n = ui_bnk.chk_n;
            break;
#endif
        default:
            break;
    }
    return n;
}

static bool _ui_listScreen(uint8_t screen)
{
    return screen == MENU_CHANNEL || screen == MENU_BANK_CHANNELS ||
           screen == MENU_CONTACTS;
}

static void _ui_listJump(int dir)
{
#ifdef CONFIG_CONTACTS_DB
    if (state.ui_screen == MENU_CONTACTS)
    {
        if (dir < 0)
            ui_contacts.pos = (ui_contacts.pos > LIST_JUMP)
                                  ? ui_contacts.pos - LIST_JUMP : 0;
        else if (ui_contacts.count > 0)
        {
            ui_contacts.pos += LIST_JUMP;
            if (ui_contacts.pos >= ui_contacts.count)
                ui_contacts.pos = ui_contacts.count - 1;
        }
        ui_contactsRefresh();
        return;
    }
#endif
    uint16_t n = _ui_listCount(state.ui_screen);
    uint16_t *row = &ui_state.menu_selected;
    int v;

#ifdef UI_OWN_BANKS
    if (state.ui_screen == MENU_BANK_CHANNELS)
        row = &ui_bnk.chk_pos;
#endif
    v = (int)*row + dir * LIST_JUMP;

    if (n == 0)
        return;
    if (v < 0)
        v = 0;
    if (v > (int)n - 1)
        v = (int)n - 1;
    *row = (uint16_t)v;
}

/* Long Up/Down in a list: first jump, then repeated from the tick. */
static bool _ui_listLongKeys(kbd_msg_t msg)
{
    if (!msg.long_press || !_ui_listScreen(state.ui_screen))
        return false;
    if (msg.keys != KEY_UP && msg.keys != KEY_DOWN)
        return false;
    list_rep_key = msg.keys;
    list_rep_tick = getTick();
    list_rep_screen = state.ui_screen;
    _ui_listJump(msg.keys == KEY_UP ? -1 : 1);
    return true;
}

/*
 * Channel number typed on the keypad (I). The digits add up while they
 * come less than NUM_ENTRY_MS apart. In a list the row follows at once;
 * on the main screen the channel is loaded once the typing stops, or on
 * OK. A number past the last channel goes to the nearest one and says
 * "No CH n".
 */
#define NUM_ENTRY_MS 1500

static struct
{
    uint16_t  value;
    uint8_t   len;
    uint8_t   screen;
    bool      pending;      /* main screen: still to be loaded */
    bool      missing;      /* the number asked does not exist */
    bool      done;         /* main screen: loaded, next digit restarts */
    bool      plan;         /* a channel of the VFO's plan, not a memory */
    long long tick;
}
num_in;

static void _ui_numCancel(void)
{
    num_in.len = 0;
    num_in.pending = false;
    num_in.missing = false;
}

/* @return the number typed so far, with this digit. */
static uint16_t _ui_numDigit(uint8_t d)
{
    long long now = getTick();

    if (num_in.len == 0 || num_in.screen != state.ui_screen ||
        now - num_in.tick >= NUM_ENTRY_MS || num_in.len >= 4 ||
        num_in.done)
    {
        num_in.value = 0;
        num_in.len = 0;
    }
    num_in.value = (uint16_t)(num_in.value * 10 + d);
    num_in.len++;
    num_in.screen = state.ui_screen;
    num_in.tick = now;
    num_in.missing = false;
    num_in.done = false;
    return num_in.value;
}

/* Bubble shown while typing, and for a while after a miss. */
static bool _ui_numShown(void)
{
    if (num_in.len == 0 || state.ui_screen != num_in.screen)
        return false;
    return num_in.pending || (getTick() - num_in.tick < NUM_ENTRY_MS);
}

static void _ui_listDigit(uint8_t d)
{
    uint16_t v = _ui_numDigit(d);
    uint16_t n = _ui_listCount(state.ui_screen);
    uint16_t row;

    if (n == 0)
        return;
    /* Channels and contacts count from 1; banks from 1, 0 is "All". */
    if (state.ui_screen == MENU_BANK)
        row = v;
    else
        row = (v > 0) ? (uint16_t)(v - 1) : 0;
    if (row > n - 1)
    {
        row = (uint16_t)(n - 1);
        num_in.missing = true;
    }
    ui_state.menu_selected = row;
}

/* A memory the radio can load, at a position of the bank or codeplug. */
static bool _ui_memLoadable(int32_t idx)
{
    channel_t ch;
    int32_t at = idx;
    uint16_t sel;

    if (idx < 0 || idx >= MEM_CHANNELS)
        return false;
    if (_ui_focusBank(&sel))
    {
        bankHdr_t bank = { 0 };

        if (mem_bankHeader(&bank, sel) == -1 ||
            idx >= bank.ch_count)
            return false;
        at = mem_bankChannel(sel, (uint16_t)idx);
        if (at < 0)
            return false;
    }
    return cps_readChannel(&ch, (uint16_t)at) != -1 &&
           _ui_channel_valid(&ch);
}

static void _ui_memGoto(bool *sync_rtx)
{
    int32_t want = (int32_t)num_in.value - 1;

    num_in.pending = false;
    num_in.done = true;
    num_in.tick = getTick();
    /* An empty slot: the bubble says so and the channel stays. */
    num_in.missing = !_ui_memLoadable(want);
    if (num_in.missing)
        return;
    num_in.len = 0;
    _ui_fsm_loadChannel((int16_t)want, sync_rtx);
    vp_announceChannelName(dual_watch_focus_channel(),
                           _ui_focusMemIndex() + 1,
                           vp_getVoiceLevelQueueFlags());
}

/* A VFO in a channel plan: digits type a channel, not a frequency. */
static bool _ui_focusPlanVfo(void)
{
    return _ui_planOn(dual_watch_focus_channel()) != CHPLAN_OFF;
}

/* Typed number to a channel of the VFO's plan, if it is one */
static void _ui_planGoto(bool *sync_rtx)
{
    channel_t *fch = dual_watch_focus_channel();
    uint8_t plan = _ui_planOn(fch);

    num_in.pending = false;
    num_in.done = true;
    num_in.tick = getTick();
    num_in.missing = plan == CHPLAN_OFF ||
                     chanPlan_freq(plan, num_in.value) == 0;
    if (num_in.missing)
        return;
    num_in.len = 0;
    _ui_planTune(fch, num_in.value);
    _ui_focusChannelChanged(fch, sync_rtx);
}

/* Typed number taken: a memory, or a channel of the VFO's plan. */
static void _ui_numGoto(bool *sync_rtx)
{
    if (num_in.plan)
        _ui_planGoto(sync_rtx);
    else
        _ui_memGoto(sync_rtx);
}

/*
 * Digits, OK and Esc on a main screen whose focus is a memory, or a VFO
 * in a channel plan.
 */
static bool _ui_numMainKeys(kbd_msg_t msg, bool *sync_rtx)
{
    static bool esc_held; /* Esc that closed the bubble, until let go */
    static long long esc_tick;

    if (esc_held && getTick() - esc_tick > NUM_ENTRY_MS)
        esc_held = false;
    if (esc_held)
    {
        /*
         * The same Esc, held (long press, repeat): it closed the bubble
         * and nothing more. It switched channel/frequency mode before.
         */
        if (msg.keys & KEY_ESC)
            return true;
        esc_held = false;
    }
    if (ui_state.edit_mode || (!_ui_focusIsMem() && !_ui_focusPlanVfo()))
        return false;
    if (num_in.pending && num_in.screen == state.ui_screen)
    {
        if (msg.keys & KEY_ENTER)
        {
            _ui_numGoto(sync_rtx);
            return true;
        }
    }
    /* Esc with the bubble up (typing, or "No CH n"): only the bubble goes */
    if ((msg.keys & KEY_ESC) && _ui_numShown())
    {
        _ui_numCancel();
        esc_held = true;
        esc_tick = getTick();
        return true;
    }
    if (msg.long_press || !input_isNumberPressed(msg) ||
        (msg.keys & ~KBD_NUM_MASK) != 0)
        return false;
    _ui_numDigit(input_getPressedNumber(msg));
    num_in.pending = true;
    num_in.plan = _ui_focusPlanVfo();
    return true;
}

/*
 * Esc on a main screen: the focused side goes from its VFO to its memory
 * channel, or back. The other side stays. The screen follows the focused
 * side, not the side the receiver is on: in dual watch side A may be on
 * a channel (MAIN_MEM) while side B, focused, is on its VFO.
 */
static void _ui_escToggleFocus(bool *sync_rtx, enum vpQueueFlags queueFlags)
{
    if (_ui_focusIsMem())
    {
        _ui_restoreFocusVfo(sync_rtx);
        state.ui_screen = MAIN_VFO;
        state.tuner_mode = VFO;
        return;
    }

    uint16_t idx = _ui_focusMemIndex();
    int result = _ui_fsm_loadChannel(idx, sync_rtx);

    /* Its channel gone: the next one there is. */
    if (result == -1)
        result = _ui_loadNearestChannel(idx, sync_rtx);
    if (result != -1)
    {
        state.ui_screen = MAIN_MEM;
        state.tuner_mode = CH;
        vp_announceChannelName(dual_watch_focus_channel(),
                               _ui_focusMemIndex(), queueFlags);
    }
}

/* Centred box with one line, as the channel number being typed. */
static void _ui_drawBubble(const char *txt)
{
    color_t fill = { 20, 20, 20, 255 };
    uint16_t w, h = 20;
    int16_t x, y = (int16_t)(CONFIG_SCREEN_HEIGHT / 2 - h / 2);

    w = (uint16_t)(gfx_getTextWidth(layout.menu_font, txt) + 16);
    x = (int16_t)((CONFIG_SCREEN_WIDTH - w) / 2);
    gfx_drawRect((point_t){ x, y }, w, h, fill, true);
    gfx_drawRect((point_t){ x, y }, w, h, ui_theme()->focus, false);
    gfx_print((point_t){ 0, (int16_t)(y + 14) }, layout.menu_font,
              TEXT_ALIGN_CENTER, color_white, "%s", txt);
}

static void _ui_drawNumEntry(void)
{
    char txt[16];
    color_t fill = { 20, 20, 20, 255 };
    uint16_t w, h = 20;
    int16_t x, y = (int16_t)(CONFIG_SCREEN_HEIGHT / 2 - h / 2);

    if (num_in.missing && !num_in.pending && num_in.plan)
        sniprintf(txt, sizeof(txt), "No CH %u", (unsigned)num_in.value);
    else if (num_in.missing && !num_in.pending)
        sniprintf(txt, sizeof(txt), "CH %u empty", (unsigned)num_in.value);
    else if (num_in.plan)
        sniprintf(txt, sizeof(txt), "%s %u%s",
                  chanPlan_name(_ui_planOn(dual_watch_focus_channel())),
                  (unsigned)num_in.value, num_in.pending ? "_" : "");
    else
        sniprintf(txt, sizeof(txt), "CH %u%s", (unsigned)num_in.value,
                  num_in.pending ? "_" : "");
    w = (uint16_t)(gfx_getTextWidth(layout.menu_font, txt) + 16);
    x = (int16_t)((CONFIG_SCREEN_WIDTH - w) / 2);
    gfx_drawRect((point_t){ x, y }, w, h, fill, true);
    gfx_drawRect((point_t){ x, y }, w, h, ui_theme()->focus, false);
    gfx_print((point_t){ 0, (int16_t)(y + 14) }, layout.menu_font,
              TEXT_ALIGN_CENTER, color_white, "%s", txt);
}

/**
 * Set dual watch. Leaving it keeps the focused side: the receiver may be
 * on the other VFO.
 */
static void _ui_dualWatchSet(uint8_t mode, bool *sync_rtx)
{
    if (mode == DW_OFF && state.dw_focus_b != state.dw_side_b)
        dual_watch_swap(sync_rtx);
    state.settings.dual_watch = mode;
    state.dw_last_activity = getTick();
    if (mode == DW_OFF)
        *sync_rtx = true;
}

/* On or off, as the shortcut notices show it. */
static const char *_ui_onOff(bool on)
{
    return on ? "ON" : "OFF";
}

/* Next value of the setting a key is given, shown for a moment. */
static void _ui_keyActionRun(keyAction_t act, bool *sync_rtx)
{
    channel_t *ch = dual_watch_focus_channel();
    settings_t *s = &state.settings;
    char t[28] = { 0 };

    switch (act)
    {
        case KEY_ACT_DUAL_WATCH:
        {
            uint8_t mode = dual_watch_next_mode(s->dual_watch, 1);

            if (scan_is_on())
            {
                sniprintf(t, sizeof(t), "Scan is on");
                break;
            }
            /* Turned on: the focus stays on the VFO in use. */
            if (s->dual_watch == DW_OFF)
                state.dw_focus_b = state.dw_side_b;
            _ui_dualWatchSet(mode, sync_rtx);
            state.ui_screen = _ui_focusIsMem() ? MAIN_MEM : MAIN_VFO;
            state.tuner_mode = _ui_focusIsMem() ? CH : VFO;
            sniprintf(t, sizeof(t), "Dual Watch %s",
                      mode == DW_RECV ? "Recv" :
                      mode == DW_DISP ? "Disp" : "OFF");
            break;
        }
        case KEY_ACT_REVERSE:
        case KEY_ACT_MONO:
        {
            freqDir_t dir = (act == KEY_ACT_REVERSE) ? FREQ_DIR_REVERSE
                                                     : FREQ_DIR_MONO;
            const char *no = _ui_freqDirToggle(dir, sync_rtx);

            if (no != NULL)
                sniprintf(t, sizeof(t), "%s", no);
            else
                sniprintf(t, sizeof(t), "%s %s", key_action_name(act),
                          _ui_onOff(freq_dir_get(_ui_focusSideB()) == dir));
            break;
        }
        case KEY_ACT_SQUELCH:
            if (!ui_modeHasSquelch(ch->mode))
            {
                sniprintf(t, sizeof(t), "No squelch");
                break;
            }
            s->sqlLevel = (s->sqlLevel >= SLEVEL_MAX) ? 0 : s->sqlLevel + 1;
            *sync_rtx = true;
            sniprintf(t, sizeof(t), "Squelch %u", (unsigned)s->sqlLevel);
            break;
        case KEY_ACT_STEP:
        {
            uint32_t hz;

            state.step_index = (state.step_index + 1) % n_freq_steps;
            hz = freq_steps[state.step_index];
            sniprintf(t, sizeof(t), "Step %u.%02u kHz",
                      (unsigned)(hz / 1000), (unsigned)(hz % 1000 / 10));
            break;
        }
        case KEY_ACT_POWER:
            ch->power = chanStep_power(ch->power, 1, false);
            _ui_focusChannelChanged(ch, sync_rtx);
            _ui_quickValue(ch, 6);
            return;
        case KEY_ACT_MODE:
            chan_dst_prepare(ch);
            _ui_cycle_mode(ch, true);
            chan_dst_follow(ch);
            _ui_focusChannelChanged(ch, sync_rtx);
            _ui_quickValue(ch, 5);
            return;
        case KEY_ACT_BANDWIDTH:
        case KEY_ACT_CTCSS:
            if (ch->mode != OPMODE_FM)
            {
                sniprintf(t, sizeof(t), "FM only");
                break;
            }
            if (act == KEY_ACT_BANDWIDTH)
                ch->bandwidth = chanStep_bandwidth(ch->bandwidth, -1,
                                                   FM_HAS_6_25);
            else
                fm_tone_quickMode(&ch->fm, FM_HAS_DCS);
            _ui_focusChannelChanged(ch, sync_rtx);
            _ui_quickValue(ch, act == KEY_ACT_BANDWIDTH ? 4 : 1);
            return;
        case KEY_ACT_TONE_BURST:
            s->tone_burst = (s->tone_burst + 1) % TONE_BURST_COUNT;
            sniprintf(t, sizeof(t), "Tone %u Hz",
                      (unsigned)tone_burst_freq(s->tone_burst));
            *sync_rtx = true;
            break;
        case KEY_ACT_DW_HOLD:
        {
            static const char *const hold[] = { "0.5 s", "1 s", "2 s" };

            s->dw_hold = (s->dw_hold + 1) % 3;
            sniprintf(t, sizeof(t), "DW Hold %s", hold[s->dw_hold]);
            break;
        }
        case KEY_ACT_EXTENDED_RX:
            s->extendedRx = !s->extendedRx;
            sniprintf(t, sizeof(t), "Extended RX %s",
                      _ui_onOff(s->extendedRx));
            break;
        case KEY_ACT_CH_DISPLAY:
            s->ch_display = (s->ch_display + 1) % CH_DISPLAY_COUNT;
            return;     /* the screen shows it */
        case KEY_ACT_HEADER:
            _ui_toggleHeader();
            return;     /* likewise */
        case KEY_ACT_BRIGHTNESS:
#ifdef CONFIG_SCREEN_BRIGHTNESS
            /* 20 to 100 by 20 */
            if (s->brightness >= 100)
                s->brightness = 20;
            else
                s->brightness = (uint8_t)((s->brightness / 20 + 1) * 20);
            _ui_changeBrightness(0);
            sniprintf(t, sizeof(t), "Brightness %u",
                      (unsigned)s->brightness);
            break;
#else
            return;
#endif
        case KEY_ACT_CLOSE_CALL:
            _ui_enterCloseCall();
            return;
        case KEY_ACT_FLASHLIGHT:
        {
            static bool lamp;       /* off when the radio starts */

            lamp = !lamp;
            if (lamp)
                platform_ledOn(WHITE);
            else
                platform_ledOff(WHITE);
            sniprintf(t, sizeof(t), "Flashlight %s", _ui_onOff(lamp));
            break;
        }
        default:
            return;
    }
    _ui_mainNotice(t);
}

/* Digit with a long-press action, down on a main screen; 0 when none. */
static uint8_t key_act_armed;

/* The digit typed, as it would have been at the press. */
static void _ui_keyActionDigit(uint8_t digit, bool *sync_rtx)
{
    kbd_msg_t m;

    m.value = 0;
    m.keys = 1u << digit;
    if (!_ui_numMainKeys(m, sync_rtx) && !_ui_focusIsMem())
        _ui_openVfoDigit(digit);
}

/**
 * Long press of a digit on the main screens (Settings > Key Shortcuts).
 * A digit with an action types its number when let go instead of at the
 * press; the next digits, and those without an action, type at the press
 * as before.
 *
 * @return true when the key was used.
 */
static bool _ui_keyActionKeys(kbd_msg_t msg, bool *sync_rtx)
{
    uint8_t digit;
    keyAction_t act;

    if (key_act_armed != 0)
    {
        uint32_t mask = 1u << key_act_armed;
        uint32_t more = msg.keys & KBD_NUM_MASK & ~mask;

        digit = key_act_armed;
        if (msg.keys & mask)
        {
            if (input_isLongPressOf(msg, mask))
            {
                key_act_armed = 0;
                if (!platform_getPttStatus())
                    _ui_keyActionRun(key_action_get(&state.settings, digit),
                                     sync_rtx);
                return true;
            }
            if (more == 0 || msg.long_press)
                return true;
        }
        key_act_armed = 0;
        _ui_keyActionDigit(digit, sync_rtx);
        /* Typed fast: the next digit is already down */
        if (more != 0)
        {
            kbd_msg_t next;

            next.value = 0;
            next.keys = more & (~more + 1u);
            if (state.ui_screen == MAIN_VFO_INPUT)
                _ui_fsm_insertVFONumber(next, sync_rtx);
            else
                _ui_keyActionDigit(input_getPressedNumber(next), sync_rtx);
        }
        return true;
    }

    if (msg.long_press || ui_state.edit_mode || _ui_numShown() ||
        !input_isNumberPressed(msg) || (msg.keys & ~KBD_NUM_MASK) != 0)
        return false;
    digit = input_getPressedNumber(msg);
    act = key_action_get(&state.settings, digit);
    if (act == KEY_ACT_NONE || msg.keys != (1u << digit))
        return false;
    key_act_armed = digit;
    return true;
}

/* Settings > Key Shortcuts: the keys, then the action of one of them. */
static keyAction_t key_act_pick;

static void _ui_keysListEvent(kbd_msg_t msg)
{
    if (msg.keys & (KEY_UP | KNOB_LEFT))
        _ui_menuUp(KEY_ACT_KEYS);
    else if (msg.keys & (KEY_DOWN | KNOB_RIGHT))
        _ui_menuDown(KEY_ACT_KEYS);
    else if (msg.keys & KEY_ENTER)
    {
        ui_state.key_digit = key_action_digit(ui_state.menu_selected);
        key_act_pick = key_action_get(&state.settings, ui_state.key_digit);
        state.ui_screen = SETTINGS_KEY_EDIT;
    }
    else if (msg.keys & KEY_ESC)
        _ui_menuBack(MENU_SETTINGS);
}

static void _ui_keyEditEvent(kbd_msg_t msg)
{
    if (msg.keys & (KEY_UP | KNOB_LEFT))
        key_act_pick = (keyAction_t)_ui_rowStep(key_act_pick,
                                                KEY_ACT_COUNT, -1);
    else if (msg.keys & (KEY_DOWN | KNOB_RIGHT))
        key_act_pick = (keyAction_t)_ui_rowStep(key_act_pick,
                                                KEY_ACT_COUNT, 1);
    else if (msg.keys & KEY_ENTER)
    {
        key_action_set(&state.settings, ui_state.key_digit, key_act_pick);
        state.ui_screen = SETTINGS_KEYS;
    }
    else if (msg.keys & KEY_ESC)
        state.ui_screen = SETTINGS_KEYS;
}

static void _ui_updateFSMEvent(bool *sync_rtx);

void ui_updateFSM(bool *sync_rtx)
{
    uint8_t old = state.ui_screen;
    uint16_t old_sel = ui_state.menu_selected;
    bool back = false;

#ifdef CONFIG_C62_CODEPLUG_LINK
    _ui_codeplugWoken();
#endif
    if (evQueue_wrPos != evQueue_rdPos &&
        evQueue[evQueue_rdPos].type == EVENT_KBD)
    {
        kbd_msg_t m;

        m.value = evQueue[evQueue_rdPos].payload;
        back = (m.keys & KEY_ESC) != 0;
        key_now = m;
        /* A key let go ends the repeat of a long Up/Down. */
        if (list_rep_key != 0 && !(m.keys & list_rep_key))
            list_rep_key = 0;
        /* Another key, or none: the long Up/Down repeat stops. */
        if (key_rep_keys != 0 && m.value != key_rep_msg)
            key_rep_keys = 0;
    }
    else
        key_now.value = 0;
    _ui_updateFSMEvent(sync_rtx);
    _ui_menuTransition(old, old_sel, back);
    _ui_closeCallGuard(sync_rtx);
}

static void _ui_updateFSMEvent(bool *sync_rtx)
{
    // Check for events
    if(evQueue_wrPos == evQueue_rdPos) return;

    // Pop an event from the queue
    uint8_t newTail = (evQueue_rdPos + 1) % MAX_NUM_EVENTS;
    event_t event   = evQueue[evQueue_rdPos];
    evQueue_rdPos   = newTail;

    // There is some event to process, we need an UI redraw.
    // UI redraw request is cancelled if we're in standby mode.
    redraw_needed = true;
    if (event.type == EVENT_KBD)
        redraw_key = true;
    if(standby) redraw_needed = false;

    // Check if battery has enough charge to operate.
    // Check is skipped if there is an ongoing transmission, since the voltage
    // drop caused by the RF PA power absorption causes spurious triggers of
    // the low battery alert.
    bool txOngoing = platform_getPttStatus();
#if !defined(PLATFORM_TTWRPLUS)
    if ((!state.emergency) && (!txOngoing) && (state.charge <= 0))
    {
#ifdef CONFIG_MESSAGES
        /* Leaving compose for the low-battery screen must release the compose
         * draft, keeping it allocated only while ui_screen == MESSAGES_COMPOSE. */
        if (state.ui_screen == MESSAGES_COMPOSE)
            _ui_endCompose(&ui_state);
#endif
        state.ui_screen = LOW_BAT;
        if(event.type == EVENT_KBD && event.payload)
        {
            state.ui_screen = MAIN_VFO;
            state.emergency = true;
        }
        return;
    }
#endif // PLATFORM_TTWRPLUS

    // Unlatch and exit from macro menu on PTT press
    if(macro_latched && txOngoing)
    {
        macro_latched = false;
        macro_menu = false;
    }

    long long now = getTick();
    // Process pressed keys
    if(event.type == EVENT_KBD)
    {
        kbd_msg_t msg;
        msg.value = event.payload;
        bool f1Handled = false;
        enum vpQueueFlags queueFlags = vp_getVoiceLevelQueueFlags();
        // If the screen was off, this press only wakes it and the keys.
        if (_ui_exitStandby(now))
        {
            last_key_tick = now;
            _ui_setKbdLight(true);
            return;
        }
        last_key_tick = now;
        _ui_setKbdLight(true);
        // If MONI is pressed, activate MACRO functions
        bool moniPressed = msg.keys & KEY_MONI;

        /*
         * PTT + MONI in FM: repeater tone burst (1750 Hz, or the
         * frequency set in Radio > Tone Burst) while MONI is held.
         * Releasing MONI is a key event without the HASH key, which
         * turns the tone off below, as for the HASH tone.
         */
        if (moniPressed && txOngoing &&
            dual_watch_focus_channel()->mode == OPMODE_FM)
        {
            if (!state.tone_enabled)
            {
                state.tone_enabled = true;
                *sync_rtx = true;
            }
            return;
        }
        if(moniPressed || macro_latched)
        {
            macro_menu = true;

            if(state.settings.macroMenuLatch == 1)
            {
                // long press moni on its own latches function.
                if (moniPressed && msg.long_press && !macro_latched)
                {
                    macro_latched = true;
                    vp_beep(BEEP_FUNCTION_LATCH_ON, LONG_BEEP);
                }
                else if (moniPressed && macro_latched)
                {
                    macro_latched = false;
                    vp_beep(BEEP_FUNCTION_LATCH_OFF, LONG_BEEP);
                }
            }

            key_act_armed = 0;
            _ui_fsm_menuMacro(msg, sync_rtx);
            return;
        }
        else
        {
            macro_menu = false;
        }
#if defined(PLATFORM_TTWRPLUS)
        // T-TWR Plus has no KEY_MONI, using KEY_VOLDOWN long press instead
        if ((msg.keys & KEY_VOLDOWN) && msg.long_press)
        {
            macro_menu = true;
            macro_latched = true;
        }
#endif // PLA%FORM_TTWRPLUS

        if(state.tone_enabled && !(msg.keys & KEY_HASH))
        {
            state.tone_enabled = false;
            *sync_rtx = true;
        }

        int priorUIScreen = state.ui_screen;
        switch(state.ui_screen)
        {
            // VFO screen
            case MAIN_VFO:
            {
                // Enable Tx in MAIN_VFO mode, except on RX-only modes
                if (state.pttDisable &&
                    freq_mode_tx_allowed(dual_watch_focus_channel()->mode))
                {
                    state.pttDisable = false;
                    *sync_rtx = true;
                }

                if (ui_state.input_locked && _ui_lockedKeys(msg, sync_rtx))
                    break;
                if (!ui_state.edit_mode && _ui_scanKeys(msg, sync_rtx))
                    break;
                if (_ui_keyActionKeys(msg, sync_rtx))
                    break;
                if (_ui_numMainKeys(msg, sync_rtx))
                    break;

                if(ui_state.edit_mode)
                {
                    #ifdef CONFIG_M17
                    if(dual_watch_focus_channel()->mode == OPMODE_M17)
                    {
                        if(msg.keys & KEY_ENTER)
                        {
                            channel_t *fch = dual_watch_focus_channel();

                            _ui_textInputConfirm(ui_state.new_callsign);
                            /* '_' is the empty cursor, not a module. */
                            if(ui_state.new_callsign[0] == '_')
                                ui_state.new_callsign[0] = '\0';
                            channel_m17_set_module(fch,
                                                   ui_state.new_callsign[0]);
                            _ui_focusChannelChanged(fch, sync_rtx);
                            ui_state.edit_mode = false;
                            vp_announceM17Info(NULL,  ui_state.edit_mode,
                                               queueFlags);
                        }
                        else if((msg.keys & KEY_HASH) && m17_hash_released)
                        {
                            channel_t *fch = dual_watch_focus_channel();

                            channel_m17_set_module(fch, '\0');
                            _ui_focusChannelChanged(fch, sync_rtx);
                            ui_state.edit_mode = false;
                            vp_announceM17Info(NULL,  ui_state.edit_mode,
                                               queueFlags);
                        }
                        else if(msg.keys & KEY_ESC)
                            // Discard selected dst ID and disable input mode
                            ui_state.edit_mode = false;
                        else if (msg.keys & KEY_F2)
                            _ui_textInputDel(ui_state.new_callsign);
                        else if(msg.keys & KEY_UP || msg.keys & KEY_DOWN ||
                                msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT)
                            _ui_textInputDel(ui_state.new_callsign);
                        else if(input_isCharPressed(msg))
                            _ui_textInputKeypad(ui_state.new_callsign, 1, msg, true);
                        if(!(msg.keys & KEY_HASH))
                            m17_hash_released = true;
                        break;
                    }
                    #endif
                }
                else
                {
                    if (msg.long_press && (msg.keys & KEY_HASH))
                    {
                        /*
                         * Long # starts the scan (_ui_scanKeys). Here only
                         * while transmitting: # is the 1750 Hz tone then,
                         * held for a repeater, and nothing else.
                         */
                    }
#ifdef CONFIG_CONTACTS_DB
                    else if (enter_armed && !(msg.keys & KEY_ENTER))
                    {
                        enter_armed = false;
                        if (msg.keys == 0)
                        {
                            ui_state.last_main_state = state.ui_screen;
                            state.ui_screen = MENU_TOP;
                        }
                    }
                    else if ((msg.keys & KEY_ENTER) && msg.long_press &&
                             enter_armed)
                    {
                        enter_armed = false;
                        ui_state.last_main_state = state.ui_screen;
                        if (!_ui_contactFromLastHeard())
                            state.ui_screen = MENU_TOP;
                    }
                    else if ((msg.keys == KEY_ENTER) && !msg.long_press &&
                             _ui_lastHeardShown())
                    {
                        enter_armed = true;
                    }
#endif
                    else if(msg.keys & KEY_ENTER)
                    {
                        // Save current main state
                        ui_state.last_main_state = state.ui_screen;
                        // Open Menu
                        state.ui_screen = MENU_TOP;
                        // The selected item will be announced when the
                        // item is first selected.
                    }
                    else if(msg.keys & KEY_ESC)
                        _ui_escToggleFocus(sync_rtx, queueFlags);
                    else if(msg.keys & KEY_HASH)
                    {
                        #ifdef CONFIG_M17
                        // Only enter edit mode when using M17
                        if(dual_watch_focus_channel()->mode == OPMODE_M17 &&
                           !_ui_focusIsMem())
                        {
                            /* A saved channel keeps its module. */
                            ui_state.edit_mode = true;
                            m17_hash_released = false;
                            _ui_textInputReset(ui_state.new_callsign,
                                    sizeof(ui_state.new_callsign));
                            vp_announceM17Info(NULL,  ui_state.edit_mode,
                                               queueFlags);
                        }
                        else
                        #endif
                        {
                            if(!state.tone_enabled)
                            {
                                state.tone_enabled = true;
                                *sync_rtx = true;
                            }
                        }
                    }
                    else if(msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
                    {
                        if (state.settings.dual_watch && _ui_focusIsMem())
                        {
                            _ui_memStep(+1, sync_rtx);
                            vp_announceChannelName(dual_watch_focus_channel(),
                                                   _ui_focusMemIndex() + 1,
                                                   queueFlags);
                        }
                        else
                        {
                            channel_t *fch = dual_watch_focus_channel();
                            if (_ui_step_pair(fch, +1, msg.long_press)) {
                                _ui_keyRepeatArm(msg);
                                _ui_focusChannelChanged(fch, sync_rtx);
                                vp_announceFrequencies(fch->rx_frequency,
                                                       fch->tx_frequency,
                                                       queueFlags);
                            }
                        }
                    }
                    else if(msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)
                    {
                        if (state.settings.dual_watch && _ui_focusIsMem())
                        {
                            _ui_memStep(-1, sync_rtx);
                            vp_announceChannelName(dual_watch_focus_channel(),
                                                   _ui_focusMemIndex() + 1,
                                                   queueFlags);
                        }
                        else
                        {
                            channel_t *fch = dual_watch_focus_channel();
                            if (_ui_step_pair(fch, -1, msg.long_press)) {
                                _ui_keyRepeatArm(msg);
                                _ui_focusChannelChanged(fch, sync_rtx);
                                vp_announceFrequencies(fch->rx_frequency,
                                                       fch->tx_frequency,
                                                       queueFlags);
                            }
                        }
                    }
                    else if(msg.keys & KEY_F1)
                    {
                        if (state.settings.vpLevel > vpBeep)
                        {// quick press repeat vp, long press summary.
                            if (msg.long_press)
                                vp_announceChannelSummary(&state.channel, 0,
                                                          state.bank, vpAllInfo);
                            else
                                vp_replayLastPrompt();
                            f1Handled = true;
                        }
                    }
                    else if(msg.long_press && (msg.keys == KEY_5))
                    {
                        _ui_enterSpectrum();
                    }
                    else if(key5_armed && !(msg.keys & KEY_5))
                    {
                        bool short5 = (msg.keys == 0);

                        key5_armed = false;
                        if (short5)
                            _ui_openVfoDigit(5);
                    }
                    else if((msg.keys == KEY_5) && !msg.long_press)
                    {
                        key5_armed = true;
                    }
                    else if(input_isNumberPressed(msg))
                    {
                        _ui_openVfoDigit(input_getPressedNumber(msg));
                    }
                }
            }
                break;
            // VFO frequency input screen
            case MAIN_VFO_INPUT:
                if(msg.keys & KEY_ENTER)
                {
                    _ui_fsm_confirmVFOInput(sync_rtx);
                }
                else if(msg.keys & KEY_ESC)
                {
                    // Cancel frequency input, return to VFO mode
                    state.ui_screen = MAIN_VFO;
                }
                else if(msg.keys & KEY_UP || msg.keys & KEY_DOWN)
                {
                    if(ui_state.input_set == SET_RX)
                    {
                        ui_state.input_set = SET_TX;
                        vp_announceInputReceiveOrTransmit(true, queueFlags);
                    }
                    else if(ui_state.input_set == SET_TX)
                    {
                        ui_state.input_set = SET_RX;
                        vp_announceInputReceiveOrTransmit(false, queueFlags);
                    }
                    // Reset input position
                    ui_state.input_position = 0;
                }
                else if(input_isNumberPressed(msg))
                {
                    _ui_fsm_insertVFONumber(msg, sync_rtx);
                }
                break;
            // MEM screen
            case MAIN_MEM:
                // Enable Tx in MAIN_MEM mode, except on RX-only modes
                if (state.pttDisable &&
                    freq_mode_tx_allowed(dual_watch_focus_channel()->mode))
                {
                    state.pttDisable = false;
                    *sync_rtx = true;
                }
                if (ui_state.input_locked && _ui_lockedKeys(msg, sync_rtx))
                    break;
                if (!ui_state.edit_mode && _ui_scanKeys(msg, sync_rtx))
                    break;
                if (_ui_keyActionKeys(msg, sync_rtx))
                    break;
                if (_ui_numMainKeys(msg, sync_rtx))
                    break;
                // M17 Destination callsign input
                if(ui_state.edit_mode)
                {
                    {
                        if(msg.keys & KEY_ENTER)
                        {
                            channel_t *fch = dual_watch_focus_channel();

                            _ui_textInputConfirm(ui_state.new_callsign);
                            /* '_' is the empty cursor, not a module. */
                            if(ui_state.new_callsign[0] == '_')
                                ui_state.new_callsign[0] = '\0';
                            channel_m17_set_module(fch,
                                                   ui_state.new_callsign[0]);
                            _ui_focusChannelChanged(fch, sync_rtx);
                            ui_state.edit_mode = false;
                        }
                        else if((msg.keys & KEY_HASH) && m17_hash_released)
                        {
                            channel_t *fch = dual_watch_focus_channel();

                            channel_m17_set_module(fch, '\0');
                            _ui_focusChannelChanged(fch, sync_rtx);
                            ui_state.edit_mode = false;
                        }
                        else if(msg.keys & KEY_ESC)
                            // Discard selected dst ID and disable input mode
                            ui_state.edit_mode = false;
                        else if(msg.keys & KEY_F1)
                        {
                            if (state.settings.vpLevel > vpBeep)
                            {
                                // Quick press repeat vp, long press summary.
                                if (msg.long_press)
                                {
                                    vp_announceChannelSummary(
                                            &state.channel,
                                            state.channel_index,
                                            state.bank,
                                            vpAllInfo);
                                }
                                else
                                {
                                    vp_replayLastPrompt();
                                }

                                f1Handled = true;
                            }
                        }
                        else if (msg.keys & KEY_F2)
                            _ui_textInputDel(ui_state.new_callsign);
                        else if(msg.keys & KEY_UP || msg.keys & KEY_DOWN ||
                                msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT)
                            _ui_textInputDel(ui_state.new_callsign);
                        else if(input_isCharPressed(msg))
                            _ui_textInputKeypad(ui_state.new_callsign, 1, msg, true);
                        if(!(msg.keys & KEY_HASH))
                            m17_hash_released = true;
                        break;
                    }
                }
                else
                {
                    if (msg.long_press && (msg.keys == KEY_5))
                    {
                        _ui_enterSpectrum();
                    }
                    /*
                     * Dual watch, focus on the VFO side: digits type its
                     * frequency, as on the VFO screen (5 on release, so
                     * a long 5 still opens the spectrum).
                     */
                    else if (key5_armed && !(msg.keys & KEY_5))
                    {
                        key5_armed = false;
                        if (msg.keys == 0)
                            _ui_openVfoDigit(5);
                    }
                    else if (!_ui_focusIsMem() && msg.keys == KEY_5 &&
                             !msg.long_press)
                    {
                        key5_armed = true;
                    }
                    else if (!_ui_focusIsMem() && !msg.long_press &&
                             input_isNumberPressed(msg) &&
                             (msg.keys & ~KBD_NUM_MASK) == 0)
                    {
                        _ui_openVfoDigit(input_getPressedNumber(msg));
                    }
                    else if (msg.long_press && (msg.keys & KEY_HASH))
                    {
                        /*
                         * Long # starts the scan (_ui_scanKeys). Here only
                         * while transmitting: # is the 1750 Hz tone then,
                         * held for a repeater, and nothing else.
                         */
                    }
#ifdef CONFIG_CONTACTS_DB
                    else if (enter_armed && !(msg.keys & KEY_ENTER))
                    {
                        enter_armed = false;
                        if (msg.keys == 0)
                        {
                            ui_state.last_main_state = state.ui_screen;
                            state.ui_screen = MENU_TOP;
                        }
                    }
                    else if ((msg.keys & KEY_ENTER) && msg.long_press &&
                             enter_armed)
                    {
                        enter_armed = false;
                        ui_state.last_main_state = state.ui_screen;
                        if (!_ui_contactFromLastHeard())
                            state.ui_screen = MENU_TOP;
                    }
                    else if ((msg.keys == KEY_ENTER) && !msg.long_press &&
                             _ui_lastHeardShown())
                    {
                        enter_armed = true;
                    }
#endif
                    else if(msg.keys & KEY_ENTER)
                    {
                        // Save current main state
                        ui_state.last_main_state = state.ui_screen;
                        // Open Menu
                        state.ui_screen = MENU_TOP;
                    }
                    else if(msg.keys & KEY_ESC)
                        _ui_escToggleFocus(sync_rtx, queueFlags);
                    else if(msg.keys & KEY_HASH)
                    {
                        // Only enter edit mode when using M17
                        if(dual_watch_focus_channel()->mode == OPMODE_M17 &&
                           !_ui_focusIsMem())
                        {
                            /* A saved channel keeps its module. */
                            ui_state.edit_mode = true;
                            m17_hash_released = false;
                            _ui_textInputReset(ui_state.new_callsign,
                                    sizeof(ui_state.new_callsign));
                        }
                        else
                        {
                            if(!state.tone_enabled)
                            {
                                state.tone_enabled = true;
                                *sync_rtx = true;
                            }
                        }
                    }
                    else if(msg.keys & KEY_F1)
                    {
                        if (state.settings.vpLevel > vpBeep)
                        {// quick press repeat vp, long press summary.
                            if (msg.long_press)
                            {
                                vp_announceChannelSummary(&state.channel,
                                                          state.channel_index+1,
                                                          state.bank, vpAllInfo);
                            }
                            else
                            {
                                vp_replayLastPrompt();
                            }

                            f1Handled = true;
                        }
                    }
                    else if(msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
                    {
                        _ui_memStep(+1, sync_rtx);
                        vp_announceChannelName(dual_watch_focus_channel(),
                                               _ui_focusMemIndex() + 1,
                                               queueFlags);
                    }
                    else if(msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)
                    {
                        _ui_memStep(-1, sync_rtx);
                        vp_announceChannelName(dual_watch_focus_channel(),
                                               _ui_focusMemIndex() + 1,
                                               queueFlags);
                    }
                }
                break;
            // Top menu screen
            case MENU_TOP:
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(menu_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(menu_num);
                else if(msg.keys & KEY_ENTER)
                {
                    switch(ui_state.menu_selected)
                    {
                        case M_BANK:
                            state.ui_screen = MENU_BANK;
                            break;
                        case M_CHANNEL:
                            state.ui_screen = MENU_CHANNEL;
                            break;
                        case M_CONTACTS:
#ifdef CONFIG_CONTACTS_DB
                            _ui_contactsOpen();
#else
                            state.ui_screen = MENU_CONTACTS;
#endif
                            break;
#ifdef CONFIG_GPS
                        case M_GPS:
                            state.ui_screen = MENU_GPS;
                            break;
#endif
#ifdef CONFIG_MESSAGES
                        case M_MESSAGES:
                            state.ui_screen = MESSAGES_LIST;
                            break;
#endif
                        case M_SETTINGS:
                            state.ui_screen = MENU_SETTINGS;
                            break;
                        case M_INFO:
                            state.ui_screen = MENU_INFO;
                            break;
                        case M_ABOUT:
                            state.ui_screen = MENU_ABOUT;
                            break;
                        case M_SPECTRUM:
                            _ui_enterSpectrum();
                            break;
                        case M_CLOSE_CALL:
                            _ui_enterCloseCall();
                            break;
                        case M_SCAN:
                            state.ui_screen = MENU_SCAN;
                            break;
#ifdef UI_APPS
                        case M_APPS:
                            ui_appsRefresh();
                            state.ui_screen = MENU_APPS;
                            break;
#endif
                    }
                    // Reset menu selection
                    ui_state.menu_selected = 0;
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(ui_state.last_main_state);
                break;
#ifdef CONFIG_CONTACTS_DB
            case MENU_CONTACTS:
                _ui_contactsListEvent(msg, &f1Handled);
                break;
            case MENU_CONTACT_CARD:
                _ui_contactCardEvent(msg, &f1Handled);
                break;
            case MENU_CONTACT_EDIT:
                _ui_contactEditEvent(msg, &f1Handled);
                break;
#endif
#ifdef CONFIG_IDENTITIES
            case MENU_IDENTITIES:
                _ui_identitiesListEvent(msg, &f1Handled, sync_rtx);
                break;
            case MENU_IDENTITY_EDIT:
                _ui_identityEditEvent(msg, sync_rtx);
                break;
#endif
            case MENU_RANGES:
                _ui_rangesListEvent(msg, &f1Handled);
                break;
            case MENU_RANGE_EDIT:
                _ui_rangeEditEvent(msg);
                break;
#ifdef UI_OWN_BANKS
            case MENU_BANK_EDIT:
                _ui_bankEditEvent(msg);
                break;
            case MENU_BANK_CHANNELS:
                _ui_bankChannelsEvent(msg);
                break;
            case MENU_CE_BANKS:
                _ui_channelBanksEvent(msg);
                break;
#endif
            // Zone menu screen
            case MENU_BANK:
            // Channel menu screen
            case MENU_CHANNEL:
#ifndef CONFIG_CONTACTS_DB
            // Contacts menu screen
            case MENU_CONTACTS:
#endif
#ifdef UI_OWN_BANKS
                if (state.ui_screen == MENU_BANK &&
                    _ui_banksMenuKeys(msg, &f1Handled))
                    break;
#endif
                if (_ui_listLongKeys(msg))
                    break;
                if (input_isNumberPressed(msg) && !msg.long_press &&
                    (msg.keys & ~KBD_NUM_MASK) == 0)
                {
                    _ui_listDigit(input_getPressedNumber(msg));
                    break;
                }
                if (state.ui_screen == MENU_BANK)
                    (void) _ui_rowRepeat();
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    // Using 1 as parameter disables menu wrap around
                    _ui_menuUp(1);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                {
                    if(state.ui_screen == MENU_BANK)
                    {
                        bankHdr_t bank;
                        // manu_selected is 0-based
                        // bank 0 means "All Channel" mode
                        // banks (1, n) are mapped to banks (0, n-1)
                        if(mem_bankHeader(&bank, ui_state.menu_selected) != -1)
                            ui_state.menu_selected += 1;
                    }
                    else if(state.ui_screen == MENU_CHANNEL)
                    {
                        channel_t channel;
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
                        if (ui_state.menu_selected + 1 < MEM_CHANNELS)
                            ui_state.menu_selected += 1;
#else
                        if(cps_readChannel(&channel, ui_state.menu_selected + 1) != -1)
                            ui_state.menu_selected += 1;
#endif
                        (void)channel;
                    }
                    else if(state.ui_screen == MENU_CONTACTS)
                    {
                        contact_t contact;
                        if(cps_readContact(&contact, ui_state.menu_selected + 1) != -1)
                            ui_state.menu_selected += 1;
                    }
                }
                else if(msg.keys & KEY_ENTER)
                {
                    if(state.ui_screen == MENU_BANK)
                    {
                        bankHdr_t newbank;
                        uint16_t row = ui_state.menu_selected;

                        // Row 0 is "All channels", then the banks
                        if(row == 0 ||
                           mem_bankHeader(&newbank, row - 1) != -1)
                        {
                            uint16_t was;
                            bool had = _ui_focusBank(&was);

                            // The VFO being edited only
                            _ui_setFocusBank(row != 0,
                                             (row != 0) ? row - 1 : 0);
                            // If we were in VFO mode, save focus VFO
                            if(ui_state.last_main_state == MAIN_VFO)
                                _ui_snapshotFocusToVfo();
                            // Load bank first channel, or the first there is
                            if ((_ui_memLoadable(0)
                                     ? _ui_fsm_loadChannel(0, sync_rtx)
                                     : _ui_loadNearestChannel(0, sync_rtx))
                                == -1)
                            {
                                // Nothing in it: the VFO keeps its bank
                                _ui_setFocusBank(had, was);
                                _ui_notice("No channel in bank");
                                break;
                            }
                            // Switch to MEM screen
                            state.ui_screen = MAIN_MEM;
                        }
                    }
                    if(state.ui_screen == MENU_CHANNEL)
                    {
                        /*
                         * Green/Enter: free slot → capture VFO + label;
                         * occupied → full channel editor. Long Enter loads.
                         */
                        if (msg.long_press)
                        {
                            if (ui_state.last_main_state == MAIN_VFO)
                                _ui_snapshotFocusToVfo();
                            if (_ui_loadListChannel(ui_state.menu_selected,
                                                    sync_rtx) != -1)
                            {
                                state.ui_screen  = MAIN_MEM;
                                state.tuner_mode = CH;
                            }
                            break;
                        }

                        channel_t existing;
                        if (cps_readChannel(&existing,
                                            ui_state.menu_selected) == 0)
                        {
                            /* A capture never replaces a channel */
                            if (close_call_is_active())
                            {
                                _ui_notice("Channel in use");
                                break;
                            }
                            _ui_startEditChannel(ui_state.menu_selected);
                        }
                        else
                        {
                            _ui_startCreateChannelFromVfo(
                                ui_state.menu_selected);
                        }
                    }
                }
                else if ((msg.keys & KEY_F1) &&
                         state.ui_screen == MENU_CHANNEL)
                {
                    /* P1: load / activate channel */
                    f1Handled = true;
                    if (ui_state.last_main_state == MAIN_VFO)
                        _ui_snapshotFocusToVfo();
                    if (_ui_loadListChannel(ui_state.menu_selected,
                                            sync_rtx) != -1)
                    {
                        state.ui_screen  = MAIN_MEM;
                        state.tuner_mode = CH;
                    }
                }
                else if ((msg.keys & KEY_F2) &&
                         state.ui_screen == MENU_CHANNEL)
                {
                    channel_t existing;
                    if (cps_readChannel(&existing,
                                        ui_state.menu_selected) == 0)
                        _ui_startDeleteChannel(ui_state.menu_selected);
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(close_call_is_active() ? MAIN_CLOSE_CALL
                                                        : MENU_TOP);
                break;
#ifdef CONFIG_GPS
            // GPS menu screen
            case MENU_GPS:
                if ((msg.keys & KEY_F1) && (state.settings.vpLevel > vpBeep))
                {// quick press repeat vp, long press summary.
                    if (msg.long_press)
                        vp_announceGPSInfo(vpGPSAll);
                    else
                        vp_replayLastPrompt();
                    f1Handled = true;
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_TOP);
                break;
#endif
            // Settings menu screen
            case MENU_SETTINGS:
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(settings_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(settings_num);
                else if(msg.keys & KEY_ENTER)
                {

                    switch(ui_state.menu_selected)
                    {
                        case S_DISPLAY:
                            state.ui_screen = SETTINGS_DISPLAY;
                            break;
#ifdef CONFIG_RTC
                        case S_TIMEDATE:
                            state.ui_screen = SETTINGS_TIMEDATE;
                            break;
#endif
#ifdef CONFIG_GPS
                        case S_GPS:
                            state.ui_screen = SETTINGS_GPS;
                            break;
#endif
                        case S_RADIO:
                            state.ui_screen = SETTINGS_RADIO;
                            break;
                        case S_FM:
                            state.ui_screen = SETTINGS_FM;
                            break;
                        case S_DIGITAL:
                            ui_state.menu_selected = 0;
                            ui_state.edit_mode = false;
                            state.ui_screen = SETTINGS_DIGITAL;
                            break;
                        case S_ACCESSIBILITY:
                            state.ui_screen = SETTINGS_ACCESSIBILITY;
                            break;
                        case S_KEYS:
                            state.ui_screen = SETTINGS_KEYS;
                            break;
                        case S_RESET2DEFAULTS:
                            state.ui_screen = SETTINGS_RESET2DEFAULTS;
                            break;
                        default:
                            state.ui_screen = MENU_SETTINGS;
                    }
                    // Reset menu selection
                    ui_state.menu_selected = 0;
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_TOP);
                break;
            // Flash backup and restore menu screen
            case MENU_BACKUP_RESTORE:
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(settings_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(settings_num);
                else if(msg.keys & KEY_ENTER)
                {

                    switch(ui_state.menu_selected)
                    {
                        case BR_BACKUP:
                            state.ui_screen = MENU_BACKUP;
                            break;
                        case BR_RESTORE:
                            state.ui_screen = MENU_RESTORE;
                            break;
                        default:
                            state.ui_screen = MENU_BACKUP_RESTORE;
                    }
                    // Reset menu selection
                    ui_state.menu_selected = 0;
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_TOP);
                break;
            case MENU_BACKUP:
            case MENU_RESTORE:
                if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_TOP);
                break;
            // Info menu screen
            case MENU_INFO:
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(info_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(info_num);
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_TOP);
                break;
            // About screen, scroll without rollover
            case MENU_ABOUT:
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                {
                    if(ui_state.menu_selected > 0)
                        ui_state.menu_selected -= 1;
                }
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    ui_state.menu_selected += 1;
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_TOP);
                break;
#ifdef CONFIG_RTC
            // Time&Date settings screen
            case SETTINGS_TIMEDATE:
                if(msg.keys & KEY_ENTER)
                {
                    // Switch to set Time&Date mode
                    state.ui_screen = SETTINGS_TIMEDATE_SET;
                    // Reset input position and selection
                    ui_state.input_position = 0;
                    memset(&ui_state.new_timedate, 0, sizeof(datetime_t));
                    vp_announceBuffer(&currentLanguage->timeAndDate,
                                      true, false, "dd/mm/yy");
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;
            // Time&Date settings screen, edit mode
            case SETTINGS_TIMEDATE_SET:
                if(msg.keys & KEY_ENTER)
                {
                    // Save time only if all digits have been inserted
                    if(ui_state.input_position < TIMEDATE_DIGITS)
                        break;
                    // Return to Time&Date menu, saving values
                    // NOTE: The user inserted a local time, we must save an UTC time
                    datetime_t utc_time = localTimeToUtc(ui_state.new_timedate,
                                                         state.settings.utc_timezone);
                    platform_setTime(utc_time);
                    state.time = utc_time;
                    vp_announceSettingsTimeDate();
                    state.ui_screen = SETTINGS_TIMEDATE;
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(SETTINGS_TIMEDATE);
                else if(input_isNumberPressed(msg))
                {
                    // Discard excess digits
                    if(ui_state.input_position > TIMEDATE_DIGITS)
                        break;
                    ui_state.input_position += 1;
                    ui_state.input_number = input_getPressedNumber(msg);
                    _ui_timedate_add_digit(&ui_state.new_timedate, ui_state.input_position,
                                            ui_state.input_number);
                }
                break;
#endif
            case SETTINGS_DISPLAY:
                if(msg.keys & KEY_LEFT || (ui_state.edit_mode &&
                   (msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)))
                {
                    switch(ui_state.menu_selected)
                    {
#ifdef CONFIG_SCREEN_BRIGHTNESS
                        case D_BRIGHTNESS:
                            _ui_changeBrightness(-5);
                            vp_announceSettingsInt(&currentLanguage->brightness, queueFlags,
                                                   state.settings.brightness);
                            break;
#endif
#ifdef CONFIG_SCREEN_CONTRAST
                        case D_CONTRAST:
                            _ui_changeContrast(-4);
                            vp_announceSettingsInt(&currentLanguage->brightness, queueFlags,
                                                   state.settings.contrast);
                            break;
#endif
                        case D_TIMER:
                            _ui_changeTimer(-1);
                            vp_announceDisplayTimer();
                            break;
                        case D_KBD:
                            _ui_changeKbdTimer(-1);
                            break;
                        case D_BATTERY:
                            state.settings.showBatteryIcon = !state.settings.showBatteryIcon;
                            break;
                        case D_CH_DISPLAY:
                            if (state.settings.ch_display == 0)
                                state.settings.ch_display =
                                    CH_DISPLAY_COUNT - 1;
                            else
                                state.settings.ch_display -= 1;
                            break;
                        case D_HEADER:
                            _ui_toggleHeader();
                            break;
                        default:
                            state.ui_screen = SETTINGS_DISPLAY;
                    }
                }
                else if(msg.keys & KEY_RIGHT || (ui_state.edit_mode &&
                        (msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)))
                {
                    switch(ui_state.menu_selected)
                    {
#ifdef CONFIG_SCREEN_BRIGHTNESS
                        case D_BRIGHTNESS:
                            _ui_changeBrightness(+5);
                            vp_announceSettingsInt(&currentLanguage->brightness, queueFlags,
                                                   state.settings.brightness);
                            break;
#endif
#ifdef CONFIG_SCREEN_CONTRAST
                        case D_CONTRAST:
                            _ui_changeContrast(+4);
                            vp_announceSettingsInt(&currentLanguage->brightness, queueFlags,
                                                   state.settings.contrast);
                            break;
#endif
                        case D_TIMER:
                            _ui_changeTimer(+1);
                            vp_announceDisplayTimer();
                            break;
                        case D_KBD:
                            _ui_changeKbdTimer(+1);
                            break;
                        case D_BATTERY:
                            state.settings.showBatteryIcon =
                                !state.settings.showBatteryIcon;
                            break;
                        case D_CH_DISPLAY:
                            state.settings.ch_display =
                                (state.settings.ch_display + 1) %
                                CH_DISPLAY_COUNT;
                            break;
                        case D_HEADER:
                            _ui_toggleHeader();
                            break;
                        default:
                            state.ui_screen = SETTINGS_DISPLAY;
                    }
                }
                else if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(display_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(display_num);
                else if(msg.keys & KEY_ENTER)
                    ui_state.edit_mode = !ui_state.edit_mode;
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;
#ifdef CONFIG_GPS
            case SETTINGS_GPS:
                if(msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT ||
                   (ui_state.edit_mode &&
                   (msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT ||
                    msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)))
                {
                    switch(ui_state.menu_selected)
                    {
                        case G_ENABLED:
                            if(state.settings.gps_enabled)
                                state.settings.gps_enabled = 0;
                            else
                                state.settings.gps_enabled = 1;
                            vp_announceSettingsOnOffToggle(&currentLanguage->gpsEnabled,
                                                           queueFlags,
                                                           state.settings.gps_enabled);
                            break;
#ifdef CONFIG_RTC
                        case G_SET_TIME:
                            state.settings.gpsSetTime = !state.settings.gpsSetTime;
                            vp_announceSettingsOnOffToggle(&currentLanguage->gpsSetTime,
                                                           queueFlags,
                                                           state.settings.gpsSetTime);
                            break;
                        case G_TIMEZONE:
                            if(msg.keys & KEY_LEFT || msg.keys & KEY_DOWN ||
                               msg.keys & KNOB_LEFT)
                                state.settings.utc_timezone -= 1;
                            else if(msg.keys & KEY_RIGHT || msg.keys & KEY_UP ||
                                    msg.keys & KNOB_RIGHT)
                                state.settings.utc_timezone += 1;
                            vp_announceTimeZone(state.settings.utc_timezone, queueFlags);
                            break;
#endif
                        default:
                            state.ui_screen = SETTINGS_GPS;
                    }
                }
                else if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(settings_gps_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(settings_gps_num);
                else if(msg.keys & KEY_ENTER)
                    ui_state.edit_mode = !ui_state.edit_mode;
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;
#endif
            // Radio Settings
            case SETTINGS_RADIO:
                // If the entry is selected with enter we are in edit_mode
                if (ui_state.edit_mode)
                {
                    switch(ui_state.menu_selected)
                    {
                        case R_OFFSET:
                            // Handle offset frequency input
#if defined(CONFIG_UI_NO_KEYBOARD)
                            if(msg.long_press && msg.keys & KEY_ENTER)
                            {
                                // Long press on CONFIG_UI_NO_KEYBOARD causes digits to advance by one
                                ui_state.new_offset /= 10;
#else
                            if(msg.keys & KEY_ENTER)
                            {
#endif
                                // Apply new offset on the edit-focus VFO
                                channel_t *fch = dual_watch_focus_channel();
                                freq_t new_freq =
                                    fch->rx_frequency + ui_state.new_offset;
                                if (_ui_freq_check_limits(new_freq))
                                {
                                    fch->tx_frequency = new_freq;
                                    _ui_focusChannelChanged(fch, sync_rtx);
                                    vp_queueStringTableEntry(&currentLanguage->offset);
                                    vp_queueFrequency(ui_state.new_offset);
                                    ui_state.edit_mode = false;
                                }
                            }
                            else
                            if(msg.keys & KEY_ESC)
                            {
                                channel_t *fch = dual_watch_focus_channel();
                                // Announce old frequency offset
                                vp_queueStringTableEntry(&currentLanguage->offset);
                                vp_queueFrequency((int32_t)fch->tx_frequency -
                                                  (int32_t)fch->rx_frequency);
                            }
                            else if(msg.keys & KEY_UP || msg.keys & KEY_DOWN ||
                                    msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT)
                            {
                                _ui_numberInputDel(&ui_state.new_offset);
                            }
#if defined(CONFIG_UI_NO_KEYBOARD)
                            else if(msg.keys & KNOB_LEFT || msg.keys & KNOB_RIGHT || msg.keys & KEY_ENTER)
#else
                            else if(input_isNumberPressed(msg))
#endif
                            {
                                _ui_numberInputKeypad(&ui_state.new_offset, msg);
                                ui_state.input_position += 1;
                            }
                            else if (msg.long_press && (msg.keys & KEY_F1) && (state.settings.vpLevel > vpBeep))
                            {
                                vp_queueFrequency(ui_state.new_offset);
                                f1Handled=true;
                            }
                            break;
                        case R_DIRECTION:
                            if(msg.keys & KEY_UP || msg.keys & KEY_DOWN ||
                               msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT ||
                               msg.keys & KNOB_LEFT || msg.keys & KNOB_RIGHT)
                            {
                                channel_t *fch = dual_watch_focus_channel();
                                int32_t off = (int32_t)fch->tx_frequency -
                                              (int32_t)fch->rx_frequency;
                                /* Invert frequency offset direction */
                                fch->tx_frequency =
                                    (freq_t)((int32_t)fch->rx_frequency - off);
                                _ui_focusChannelChanged(fch, sync_rtx);
                            }
                            break;
                        case R_STEP:
                            if (msg.keys & KEY_UP || msg.keys & KEY_RIGHT || msg.keys & KNOB_RIGHT)
                            {
                                // Cycle over the available frequency steps
                                state.step_index++;
                                state.step_index %= n_freq_steps;
                            }
                            else if(msg.keys & KEY_DOWN || msg.keys & KEY_LEFT || msg.keys & KNOB_LEFT)
                            {
                                state.step_index += n_freq_steps;
                                state.step_index--;
                                state.step_index %= n_freq_steps;
                            }
                            break;
                        case R_DUAL_WATCH:
                            if (msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT ||
                                msg.keys & KEY_UP || msg.keys & KEY_DOWN ||
                                msg.keys & KNOB_LEFT || msg.keys & KNOB_RIGHT)
                            {
                                int dir = (msg.keys & (KEY_LEFT | KEY_DOWN |
                                                       KNOB_LEFT))
                                              ? -1
                                              : 1;
                                uint8_t mode = dual_watch_next_mode(
                                    state.settings.dual_watch, dir);

                                _ui_dualWatchSet(mode, sync_rtx);
                                if (mode == DW_OFF)
                                    ui_state.last_main_state =
                                        state.channel_is_mem ? MAIN_MEM
                                                             : MAIN_VFO;
                            }
                            break;
                        case R_DW_HOLD:
                            if (msg.keys & KEY_UP || msg.keys & KEY_RIGHT ||
                                msg.keys & KNOB_RIGHT)
                            {
                                state.settings.dw_hold =
                                    (state.settings.dw_hold + 1) % 3;
                            }
                            else if (msg.keys & KEY_DOWN ||
                                     msg.keys & KEY_LEFT ||
                                     msg.keys & KNOB_LEFT)
                            {
                                state.settings.dw_hold =
                                    (state.settings.dw_hold + 2) % 3;
                            }
                            break;
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
                        case R_EXTENDED_RX:
                            if (msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT
                                || msg.keys & KEY_UP || msg.keys & KEY_DOWN
                                || msg.keys & KNOB_LEFT
                                || msg.keys & KNOB_RIGHT)
                                state.settings.extendedRx =
                                    !state.settings.extendedRx;
                            break;
                        case R_TONE_BURST:
                            if (msg.keys & KEY_UP || msg.keys & KEY_RIGHT ||
                                msg.keys & KNOB_RIGHT)
                                state.settings.tone_burst =
                                    (state.settings.tone_burst + 1) %
                                    TONE_BURST_COUNT;
                            else if (msg.keys & KEY_DOWN ||
                                     msg.keys & KEY_LEFT ||
                                     msg.keys & KNOB_LEFT)
                                state.settings.tone_burst =
                                    (state.settings.tone_burst +
                                     TONE_BURST_COUNT - 1) %
                                    TONE_BURST_COUNT;
                            break;
#endif
                        case R_SPECTRUM_BINS:
                            if (msg.keys & KEY_UP || msg.keys & KEY_RIGHT ||
                                msg.keys & KNOB_RIGHT)
                                state.settings.spectrum_bins =
                                    spectrum_bins_next(
                                        state.settings.spectrum_bins, true);
                            else if (msg.keys & KEY_DOWN ||
                                     msg.keys & KEY_LEFT ||
                                     msg.keys & KNOB_LEFT)
                                state.settings.spectrum_bins =
                                    spectrum_bins_next(
                                        state.settings.spectrum_bins, false);
                            break;
                        case R_SPECTRUM_JUMP:
                        {
                            uint8_t j = (uint8_t)_ui_spectrum_jump();

                            if ((msg.keys & KEY_UP || msg.keys & KEY_RIGHT ||
                                 msg.keys & KNOB_RIGHT) &&
                                j < SPECTRUM_JUMP_MAX)
                                j++;
                            else if ((msg.keys & KEY_DOWN ||
                                      msg.keys & KEY_LEFT ||
                                      msg.keys & KNOB_LEFT) &&
                                     j > SPECTRUM_JUMP_MIN)
                                j--;
                            state.settings.spectrum_jump = j;
                            break;
                        }
                        case R_SPECTRUM_VIEW:
                            if (msg.keys & KEY_UP || msg.keys & KEY_RIGHT ||
                                msg.keys & KNOB_RIGHT)
                                _ui_spectrumView(true);
                            else if (msg.keys & KEY_DOWN ||
                                     msg.keys & KEY_LEFT ||
                                     msg.keys & KNOB_LEFT)
                                _ui_spectrumView(false);
                            break;
                        case R_TX_CORR:
                        {
                            /* 10 Hz a press, 100 Hz held */
                            int c = state.settings.txFreqCorr;
                            int d = msg.long_press ? 10 : 1;

                            if (c < -TX_FREQ_CORR_MAX ||
                                c > TX_FREQ_CORR_MAX)
                                c = 0;
                            if (msg.keys & KEY_UP || msg.keys & KEY_RIGHT ||
                                msg.keys & KNOB_RIGHT)
                                c += d;
                            else if (msg.keys & KEY_DOWN ||
                                     msg.keys & KEY_LEFT ||
                                     msg.keys & KNOB_LEFT)
                                c -= d;
                            if (c > TX_FREQ_CORR_MAX)
                                c = TX_FREQ_CORR_MAX;
                            if (c < -TX_FREQ_CORR_MAX)
                                c = -TX_FREQ_CORR_MAX;
                            if (c != state.settings.txFreqCorr)
                            {
                                state.settings.txFreqCorr = (int8_t) c;
                                *sync_rtx = true;
                            }
                            break;
                        }
                        case R_REVERSE:
                        case R_MONO:
                            if (msg.keys & (KEY_LEFT | KEY_RIGHT | KEY_UP |
                                            KEY_DOWN | KNOB_LEFT |
                                            KNOB_RIGHT))
                            {
                                const char *no = _ui_freqDirToggle(
                                    ui_state.menu_selected == R_REVERSE
                                        ? FREQ_DIR_REVERSE
                                        : FREQ_DIR_MONO,
                                    sync_rtx);

                                if (no != NULL)
                                    _ui_notice(no);
                            }
                            break;
                        case R_MIC_NOISE:
                            if (msg.keys & (KEY_LEFT | KEY_RIGHT | KEY_UP |
                                            KEY_DOWN | KNOB_LEFT |
                                            KNOB_RIGHT))
                            {
                                state.settings.micNoiseOff =
                                    !state.settings.micNoiseOff;
                                *sync_rtx = true;
                            }
                            break;
                        case R_MIC_GAIN:
                        case R_MIC_GAIN_DIG:
                        {
                            /* 1 dB a press (held: repeated) */
                            bool dig = (ui_state.menu_selected ==
                                        R_MIC_GAIN_DIG);
                            int8_t *set = dig ? &state.settings.micGainDig
                                              : &state.settings.micGain;
                            int lo = dig ? MIC_GAIN_DIG_MIN_DB
                                         : MIC_GAIN_MIN_DB;
                            int hi = dig ? MIC_GAIN_DIG_MAX_DB
                                         : MIC_GAIN_MAX_DB;
                            int g = *set;

                            if (g < lo || g > hi)
                                g = 0;
                            if (msg.keys & KEY_UP || msg.keys & KEY_RIGHT ||
                                msg.keys & KNOB_RIGHT)
                                g++;
                            else if (msg.keys & KEY_DOWN ||
                                     msg.keys & KEY_LEFT ||
                                     msg.keys & KNOB_LEFT)
                                g--;
                            if (g > hi)
                                g = hi;
                            if (g < lo)
                                g = lo;
                            if (g != *set)
                            {
                                *set = (int8_t) g;
                                *sync_rtx = true;
                            }
                            break;
                        }
                        default:
                            state.ui_screen = SETTINGS_RADIO;
                    }
                    // If ENTER or ESC are pressed, exit edit mode, R_OFFSET
                    // and callsign text input are managed separately
                    if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if ((msg.keys & KEY_ENTER) &&
                             ui_state.menu_selected != R_OFFSET)
                        ui_state.edit_mode = false;
                }
                else if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(settings_radio_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(settings_radio_num);
                else if(msg.keys & KEY_ENTER) {
                    ui_state.edit_mode = true;
                    // If we are entering R_OFFSET clear temp offset
                    if (ui_state.menu_selected == R_OFFSET)
                        ui_state.new_offset = 0;
                    // Reset input position
                    ui_state.input_position = 0;
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;
#ifdef CONFIG_M17
            // M17 Settings
            case SETTINGS_M17:
                if(ui_state.edit_mode)
                {
                    switch (ui_state.menu_selected)
                    {
                        case M17_METATEXT:
                            // Handle text input for the M17 meta text
                            if(msg.keys & KEY_ENTER)
                            {
                                _ui_textInputConfirm(ui_state.new_meta_text);
                                // Save selected message and disable input mode
                                strncpy(state.settings.M17_meta_text, ui_state.new_meta_text, 52);
                                ui_state.edit_meta_text = false;
                                ui_state.edit_mode = false;
                                vp_announceBuffer(&currentLanguage->metaText,
                                                  false, true, state.settings.M17_meta_text);
                            }
                            else if(msg.keys & KEY_ESC)
                            {
                                // Discard selected message and disable input mode
                                ui_state.edit_meta_text = false;
                                ui_state.edit_mode = false;
                                vp_announceBuffer(&currentLanguage->metaText,
                                                  false, true, state.settings.M17_meta_text);
                            }
                            else if (msg.keys & KEY_F2)
                            {
                                _ui_textInputDel(ui_state.new_meta_text);
                            }
                            else if(msg.keys & KEY_UP || msg.keys & KEY_DOWN ||
                                     msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT)
                            {
                                _ui_textInputDel(ui_state.new_meta_text);
                            }
                            else if(input_isCharPressed(msg))
                            {
                                _ui_textInputKeypad(ui_state.new_meta_text, 52, msg, false);
                            }
                            else if (msg.long_press && (msg.keys & KEY_F1) && (state.settings.vpLevel > vpBeep))
                            {
                                vp_announceBuffer(&currentLanguage->metaText,
                                                  true, true, ui_state.new_meta_text);
                                f1Handled=true;
                            }
                            break;
                        case M17_CAN:
                        {
                            /* Typed (0 to 15) or Up/Down */
                            channel_t *mch = dual_watch_focus_channel();
                            uint32_t can = mch->m17.txCan;
                            int r = NUM_KEY_OTHER;

                            if (mch->mode == OPMODE_M17)
                                r = _ui_numEditKey(msg, &can, 0, 15, 10);
                            if (r == NUM_KEY_CHANGED || r == NUM_KEY_CANCEL)
                            {
                                mch->m17.txCan = (uint8_t) can;
                                mch->m17.rxCan = (uint8_t) can;
                                _ui_focusChannelChanged(mch, sync_rtx);
                            }
                            if (r != NUM_KEY_OTHER)
                            {
                                if (r != NUM_KEY_CHANGED)
                                    ui_state.edit_mode = false;
                            }
                            else if(msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)
                                _ui_changeM17Can(-1, sync_rtx);
                            else if(msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
                                _ui_changeM17Can(+1, sync_rtx);
                            else if(msg.keys & KEY_ENTER)
                                ui_state.edit_mode = !ui_state.edit_mode;
                            else if(msg.keys & KEY_ESC)
                                ui_state.edit_mode = false;
                            break;
                        }
                        case M17_CAN_RX:
                            if(msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT ||
                                (ui_state.edit_mode &&
                                 (msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT ||
                                  msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)))
                            {
                                state.settings.m17_can_rx =
                                    !state.settings.m17_can_rx;
                            }
                            else if(msg.keys & KEY_ENTER)
                                ui_state.edit_mode = !ui_state.edit_mode;
                            else if(msg.keys & KEY_ESC)
                                ui_state.edit_mode = false;
                            break;
                    }
                }
                else
                {
                    if(msg.keys & KEY_ENTER)
                    {
                        // Enable edit mode
                        ui_state.edit_mode = true;
                        if (ui_state.menu_selected == M17_CAN)
                            _ui_numEditBegin(
                                dual_watch_focus_channel()->m17.txCan);

                        if(ui_state.menu_selected == M17_METATEXT)
                        {
                            //   ui_state.edit_mode = false;
                            ui_state.edit_meta_text = true;
                            _ui_textInputReset(ui_state.new_meta_text,
                                    sizeof(ui_state.new_meta_text));
                            vp_announceBuffer(&currentLanguage->metaText,
                                            true, true, ui_state.new_meta_text);
                        }
                    }
                    else if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                        _ui_menuUp(settings_m17_num);
                    else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                        _ui_menuDown(settings_m17_num);
                    else if((msg.keys & KEY_RIGHT) && (ui_state.menu_selected == M17_CAN))
                            _ui_changeM17Can(+1, sync_rtx);
                    else if((msg.keys & KEY_LEFT)  && (ui_state.menu_selected == M17_CAN))
                            _ui_changeM17Can(-1, sync_rtx);
                    else if(msg.keys & KEY_ESC)
                    {
                        *sync_rtx = true;
                        ui_state.menu_selected =
                            (uint8_t) _ui_dvMenuIndex(DV_KIND_M17);
                        state.ui_screen = SETTINGS_DIGITAL;
                    }
                }
                break;
#endif
#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
            case SETTINGS_TETRA:
                if (ui_state.edit_mode)
                {
                    switch (ui_state.menu_selected)
                    {
                        case T_AFC:
                            if (msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT ||
                                msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT ||
                                msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
                            {
                                state.settings.tetraAfcOff =
                                    !state.settings.tetraAfcOff;
                            }
                            else if (msg.keys & KEY_ENTER ||
                                     msg.keys & KEY_ESC)
                                ui_state.edit_mode = false;
                            break;
                    }
                }
                else if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(settings_tetra_num);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(settings_tetra_num);
                else if (msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT)
                {
                    /* Toggle at once, as for the M17 CAN RX check */
                    if (ui_state.menu_selected == T_AFC)
                        state.settings.tetraAfcOff =
                            !state.settings.tetraAfcOff;
                }
                else if (msg.keys & KEY_ENTER)
                    ui_state.edit_mode = true;
                else if (msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;
#endif
            case MENU_SCAN:
                _ui_menuScanEvent(msg, sync_rtx);
                break;
#ifdef UI_APPS
            case MENU_APPS:
                _ui_menuAppsEvent(msg, sync_rtx);
                break;
#endif
            case SETTINGS_KEYS:
                _ui_keysListEvent(msg);
                break;
            case SETTINGS_KEY_EDIT:
                _ui_keyEditEvent(msg);
                break;
            case MENU_CHAN_PLANS:
                _ui_planListEvent(msg, sync_rtx);
                break;
#ifdef CONFIG_APPS
            case APP_RUN:
                _ui_appRunEvent(msg, sync_rtx);
                break;
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
            case APP_CODEPLUG:
                _ui_codeplugEvent(msg, sync_rtx);
                break;
#endif

            case SETTINGS_FM:
                if (ui_state.edit_mode)
                {
                    channel_t *fch = dual_watch_focus_channel();

                    if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;

                    switch (ui_state.menu_selected)
                    {
                        case FM_RxToneType:
                        case FM_RxToneCode:
                        case FM_TxToneType:
                        case FM_TxToneCode:
                        {
                            uint8_t row = ui_state.menu_selected;
                            bool tx = row >= FM_TxToneType;
                            int dir = 0;

                            if (msg.keys & (KEY_UP | KNOB_RIGHT))
                                dir = 1;
                            else if (msg.keys & (KEY_DOWN | KNOB_LEFT))
                                dir = -1;
                            else if (msg.keys & KEY_ENTER)
                                ui_state.edit_mode = false;
                            if (dir == 0)
                                break;
                            if (row == FM_RxToneType || row == FM_TxToneType)
                                fm_tone_stepType(&fch->fm, tx, dir,
                                                 FM_HAS_DCS);
                            else
                                fm_tone_stepValue(&fch->fm, tx, dir);
                            _ui_focusChannelChanged(fch, sync_rtx);
                            break;
                        }
                        case FM_Bandwidth:
                            /* Wide 25, narrow 12.5, C62: 6.25 kHz */
                            if (msg.keys & (KEY_UP | KEY_DOWN |
                                            KNOB_LEFT | KNOB_RIGHT))
                            {
                                fch->bandwidth = chanStep_bandwidth(
                                    fch->bandwidth,
                                    (msg.keys & (KEY_UP | KNOB_RIGHT)) ? 1
                                                                       : -1,
                                    FM_HAS_6_25);
                                _ui_focusChannelChanged(fch, sync_rtx);
                                vp_announceBandwidth(fch->bandwidth,
                                                     queueFlags);
                            }
                            else if (msg.keys & KEY_ENTER)
                                ui_state.edit_mode = false;
                            break;
                    }
                }
                else if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(settings_fm_num);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(settings_fm_num);
                else if (msg.keys & KEY_ENTER)
                    ui_state.edit_mode = !ui_state.edit_mode;
                else if (msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                else if (msg.keys & KEY_ENTER)
                    ui_state.edit_mode = !ui_state.edit_mode;
                else if (msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;

            case SETTINGS_DIGITAL:
                if (ui_state.edit_mode)
                {
                    if (msg.keys & KEY_ENTER)
                    {
                        _ui_textInputConfirm(ui_state.new_callsign);
                        strncpy(state.settings.callsign,
                                ui_state.new_callsign, 10);
                        memset(state.dv.dstar_my, ' ', 8);
                        memcpy(state.dv.dstar_my, state.settings.callsign, 8);
                        memset(state.dv.ysf_src, ' ', 10);
                        memcpy(state.dv.ysf_src, state.settings.callsign, 10);
                        /* The default identity follows the callsign. */
                        _ui_identityDefaultCall(state.settings.callsign);
                        ui_state.edit_mode = false;
                    }
                    else if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2 || msg.keys & KEY_UP ||
                             msg.keys & KEY_DOWN || msg.keys & KEY_LEFT ||
                             msg.keys & KEY_RIGHT)
                        _ui_textInputDel(ui_state.new_callsign);
                    else if (input_isCharPressed(msg))
                        _ui_textInputKeypad(ui_state.new_callsign, 9, msg, true);
                }
                else if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp((uint8_t) _ui_dvMenuCount());
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown((uint8_t) _ui_dvMenuCount());
                else if (msg.keys & KEY_ENTER)
                {
                    int kind = _ui_dvMenuKind(ui_state.menu_selected);

#ifdef CONFIG_IDENTITIES
                    /*
                     * Identities: every own callsign and ID. The default
                     * one (the star) is what a VFO sends in every mode;
                     * a channel may pick another in its editor.
                     */
                    if (kind == DV_KIND_CALL)
                        _ui_identitiesOpen();
                    else
#endif
                    if (kind == DV_KIND_CALL)
                    {
                        ui_state.edit_mode = true;
                        _ui_textInputReset(ui_state.new_callsign,
                                           sizeof(ui_state.new_callsign));
                        sniprintf(ui_state.new_callsign,
                                  sizeof(ui_state.new_callsign), "%s",
                                  state.settings.callsign);
                    }
                    else if (kind == DV_KIND_M17)
                    {
                        ui_state.menu_selected = 0;
                        ui_state.edit_mode = false;
                        state.ui_screen = SETTINGS_M17;
                    }
#if defined(CONFIG_TETRA) || defined(CONFIG_TETRA_AFC)
                    else if (kind == DV_KIND_TETRA)
                    {
                        ui_state.menu_selected = 0;
                        ui_state.edit_mode = false;
                        state.ui_screen = SETTINGS_TETRA;
                    }
#endif
#ifdef CONFIG_DMR
                    else if (kind == DV_KIND_DMR)
                    {
                        ui_state.menu_selected = 0;
                        ui_state.edit_mode = false;
                        state.ui_screen = SETTINGS_DMR;
                    }
#endif
#ifdef CONFIG_P25_RX
                    else if (kind == DV_KIND_P25)
                    {
                        ui_state.menu_selected = 0;
                        ui_state.edit_mode = false;
                        state.ui_screen = SETTINGS_P25;
                    }
#endif
                    else
                    {
                        ui_state.dv_page = 1;
                        if (kind == DV_KIND_NXDN)
                            ui_state.dv_page = 2;
                        else if (kind == DV_KIND_DPMR)
                            ui_state.dv_page = 3;
                        else if (kind == DV_KIND_YSF)
                            ui_state.dv_page = 4;
                        ui_state.menu_selected =
                            _ui_dvRowMap(ui_state.dv_page, 0);
                        ui_state.edit_mode = false;
                        state.ui_screen = SETTINGS_DV_PAGE;
                    }
                }
                else if (msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;

            case SETTINGS_DV_PAGE:
                _ui_dvPageKeys(msg, sync_rtx);
                break;

#ifdef CONFIG_TETRA
            case SETTINGS_TETRA:
                if (ui_state.edit_mode && ui_state.menu_selected == T_LIST)
                {
                    channel_t *tch = dual_watch_focus_channel();
                    int dir = 0;

                    if (msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
                        dir = 1;
                    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)
                        dir = -1;
                    else if (msg.keys & KEY_ENTER || msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    if (dir != 0)
                    {
                        int n = (int) tch->tetra.list_index + dir;
                        int max = (int) TETRA_LIST_MAX;

                        if (n < 0)
                            n = max;
                        if (n > max)
                            n = 0;
                        tch->tetra.list_index = (uint8_t) n;
                        chan_dst_setTetraGssi(tch, 0);
                        if (tch->tetra.list_index != 0)
                            tch->tetra.listen_all = 0;
                        _ui_focusChannelChanged(tch, sync_rtx);
                    }
                    break;
                }
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(T_NUM);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(T_NUM);
                else if(msg.keys & KEY_ENTER)
                {
                    channel_t *tch = dual_watch_focus_channel();
                    switch(ui_state.menu_selected)
                    {
#ifdef CONFIG_TETRA_AFC
                        case T_AFC:
                            state.settings.tetraAfcOff =
                                !state.settings.tetraAfcOff;
                            break;
#endif
                        case T_LISTEN_ALL:
                            tch->tetra.listen_all = !tch->tetra.listen_all;
                            if (tch->tetra.listen_all)
                            {
                                tch->tetra.list_index = 0;
                                chan_dst_setTetraGssi(tch, 0);
                            }
                            _ui_focusChannelChanged(tch, sync_rtx);
                            break;
                        case T_LIST:
                            ui_state.edit_mode = true;
                            break;
                        case T_GROUPS:
                            ui_state.menu_selected = 0;
                            state.ui_screen = SETTINGS_TETRA_GROUPS;
                            break;
                        case T_LISTS:
                            ui_state.menu_selected = 0;
                            state.ui_screen = SETTINGS_TETRA_LISTS;
                            break;
                        case T_ISSI:
                        case T_GSSI:
                            ui_state.edit_mode = !ui_state.edit_mode;
                            if (ui_state.edit_mode)
                            {
                                ui_state.new_offset =
                                    _ui_tetraId(tch, ui_state.menu_selected);
                                ui_state.input_position = 0;
                                _ui_numEditBegin(ui_state.new_offset);
                            }
                            else
                            {
                                _ui_tetraSetId(tch, ui_state.menu_selected,
                                               ui_state.new_offset);
                                _ui_focusChannelChanged(tch, sync_rtx);
                                *sync_rtx = true;
                            }
                            break;
                    }
                }
                else if (ui_state.edit_mode &&
                         (ui_state.menu_selected == T_ISSI ||
                          ui_state.menu_selected == T_GSSI))
                {
                    channel_t *tch = dual_watch_focus_channel();
                    if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                    {
                        /* P2 backspace on numeric ISSI: divide by 10 */
                        ui_state.new_offset /= 10;
                        if (ui_state.input_position > 0)
                            ui_state.input_position -= 1;
                    }
                    else if (input_isNumberPressed(msg))
                    {
                        /* 24 bits; past them, refused with a bubble */
                        uint32_t v = ui_state.new_offset;

                        if (_ui_numEditKey(msg, &v, 0, 16777215u, 10) ==
                            NUM_KEY_CHANGED)
                        {
                            ui_state.new_offset = v;
                            ui_state.input_position += 1;
                        }
                    }
                    else if (msg.keys & (KEY_UP | KNOB_RIGHT | KEY_DOWN |
                                         KNOB_LEFT))
                    {
                        bool up = (msg.keys & (KEY_UP | KNOB_RIGHT)) != 0;

                        uint32_t st = msg.long_press ? NUM_LONG_STEP : 1u;

                        /* Long press: by 10, again while held */
                        numEdit_stepped(&num_edit);
                        _ui_keyRepeatArm(msg);
                        if (up)
                            ui_state.new_offset = (ui_state.new_offset > 16777215u - st)
                                                      ? 16777215u
                                                      : ui_state.new_offset + st;
                        else
                            ui_state.new_offset = (ui_state.new_offset < st)
                                                      ? 0u
                                                      : ui_state.new_offset - st;
                    }
                    else if (msg.keys & KEY_ENTER)
                    {
                        _ui_tetraSetId(tch, ui_state.menu_selected,
                                       ui_state.new_offset);
                        ui_state.edit_mode = false;
                        *sync_rtx = true;
                    }
                }
                else if(msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected =
                        (uint8_t) _ui_dvMenuIndex(DV_KIND_TETRA);
                    state.ui_screen = SETTINGS_DIGITAL;
                }
                break;
            case SETTINGS_TETRA_GROUPS:
                if (ui_state.edit_mode && ui_state.group_label_edit)
                {
                    /* Label text edit (Enter or P1). Enter held on: the
                     * GSSI instead (the short press opened the label). */
                    if (msg.long_press && (msg.keys & KEY_ENTER))
                    {
                        ui_state.group_label_edit = false;
                        ui_state.input_set = 0;
                        ui_state.new_offset =
                            state.tetra_groups[ui_state.menu_selected].gssi;
                        ui_state.input_position = 0;
                        _ui_numEditBegin(ui_state.new_offset);
                    }
                    else if (msg.keys & KEY_ENTER)
                    {
                        _ui_textInputConfirm(ui_state.new_channel_name);
                        memset(state.tetra_groups[ui_state.menu_selected].name,
                               0, TETRA_GROUP_NAME_SIZE);
                        strncpy(state.tetra_groups[ui_state.menu_selected].name,
                                ui_state.new_channel_name,
                                TETRA_GROUP_NAME_SIZE - 1);
                        nvm_writeTetraGroups(state.tetra_groups);
                        ui_state.edit_mode = false;
                        ui_state.group_label_edit = false;
                        ui_state.input_set = 0;
                    }
                    else if (msg.keys & KEY_ESC)
                    {
                        ui_state.edit_mode = false;
                        ui_state.group_label_edit = false;
                        ui_state.input_set = 0;
                    }
                    else if (msg.keys & KEY_F2)
                        _ui_textInputDel(ui_state.new_channel_name);
                    else if (input_isCharPressed(msg))
                        _ui_textInputKeypad(ui_state.new_channel_name,
                                            TETRA_GROUP_NAME_SIZE - 1,
                                            msg, false);
                }
                else if (ui_state.edit_mode &&
                         (msg.keys & (KEY_UP | KNOB_RIGHT | KEY_DOWN |
                                      KNOB_LEFT)))
                {
                    /* GSSI being edited: Up/Down step it */
                    bool up = (msg.keys & (KEY_UP | KNOB_RIGHT)) != 0;

                    uint32_t st = msg.long_press ? NUM_LONG_STEP : 1u;

                    /* Long press: by 10, again while held */
                    numEdit_stepped(&num_edit);
                    _ui_keyRepeatArm(msg);
                    if (up)
                        ui_state.new_offset = (ui_state.new_offset > 16777215u - st)
                                                  ? 16777215u
                                                  : ui_state.new_offset + st;
                    else
                        ui_state.new_offset = (ui_state.new_offset < st)
                                                  ? 0u
                                                  : ui_state.new_offset - st;
                }
                else if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(TETRA_GROUP_MAX);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(TETRA_GROUP_MAX);
                else if (ui_state.edit_mode)
                {
                    /* GSSI numeric edit */
                    if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                    {
                        ui_state.new_offset /= 10;
                        if (ui_state.input_position > 0)
                            ui_state.input_position -= 1;
                    }
                    else if ((msg.keys & KEY_ENTER) && !msg.long_press)
                    {
                        uint8_t gi = ui_state.menu_selected;
                        bool unnamed = state.tetra_groups[gi].name[0] == '\0';

                        state.tetra_groups[gi].gssi = ui_state.new_offset;
                        if (unnamed)
                        {
                            sniprintf(state.tetra_groups[gi].name,
                                      TETRA_GROUP_NAME_SIZE, "G%lu",
                                      (unsigned long)ui_state.new_offset);
                        }
                        nvm_writeTetraGroups(state.tetra_groups);
                        ui_state.edit_mode = false;
                        *sync_rtx = true;
                        /* A new group: its label next */
                        if (unnamed && ui_state.new_offset != 0)
                        {
                            ui_state.edit_mode = true;
                            _ui_textInputReset(ui_state.new_channel_name,
                                               TETRA_GROUP_NAME_SIZE);
                            ui_state.group_label_edit = true;
                        }
                    }
                    else if (input_isNumberPressed(msg))
                    {
                        uint32_t v = ui_state.new_offset;

                        if (_ui_numEditKey(msg, &v, 0, 16777215u, 10) ==
                            NUM_KEY_CHANGED)
                        {
                            ui_state.new_offset = v;
                            ui_state.input_position += 1;
                        }
                    }
                }
                else if ((msg.keys & KEY_F2) &&
                         state.tetra_groups[ui_state.menu_selected].gssi != 0)
                {
                    /* P2: empty the slot (lists keep its bit, unused) */
                    memset(&state.tetra_groups[ui_state.menu_selected], 0,
                           sizeof(tetraGroup_t));
                    nvm_writeTetraGroups(state.tetra_groups);
                    *sync_rtx = true;
                }
                else if (((msg.keys & KEY_F1) || (msg.keys & KEY_ENTER)) &&
                         !msg.long_press &&
                         state.tetra_groups[ui_state.menu_selected].gssi != 0)
                {
                    /* Enter or P1: the group's label */
                    f1Handled = (msg.keys & KEY_F1) != 0;
                    ui_state.edit_mode = true;
                    _ui_textInputReset(ui_state.new_channel_name,
                                       TETRA_GROUP_NAME_SIZE);
                    ui_state.group_label_edit = true;
                    strncpy(ui_state.new_channel_name,
                            state.tetra_groups[ui_state.menu_selected].name,
                            TETRA_GROUP_NAME_SIZE - 1);
                    ui_state.input_position =
                        (uint8_t)strnlen(ui_state.new_channel_name,
                                         TETRA_GROUP_NAME_SIZE);
                    if (ui_state.input_position > 0)
                        ui_state.input_position -= 1;
                }
                else if (msg.keys & KEY_ENTER)
                {
                    /* Enter on an empty slot, or held: the GSSI */
                    ui_state.edit_mode = true;
                    ui_state.group_label_edit = false;
                    ui_state.input_set = 0;
                    ui_state.new_offset =
                        state.tetra_groups[ui_state.menu_selected].gssi;
                    ui_state.input_position = 0;
                    _ui_numEditBegin(ui_state.new_offset);
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(SETTINGS_TETRA);
                break;
            case SETTINGS_TETRA_LISTS:
                if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(TETRA_LIST_MAX);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(TETRA_LIST_MAX);
                else if(msg.keys & KEY_ENTER)
                {
                    /* Enter: edit existing or initialise empty list */
                    ui_state.edit_list_index = ui_state.menu_selected;
                    if (state.tetra_lists[ui_state.edit_list_index].name[0] ==
                        '\0')
                    {
                        sniprintf(state.tetra_lists[ui_state.edit_list_index].name,
                                  TETRA_LIST_NAME_SIZE, "List %u",
                                  ui_state.edit_list_index + 1);
                        nvm_writeTetraLists(state.tetra_lists);
                    }
                    ui_state.menu_selected = 0;
                    ui_state.edit_mode = false;
                    state.ui_screen = SETTINGS_TETRA_LIST_EDIT;
                }
                else if (msg.keys & KEY_F2)
                {
                    /* P2: delete list with confirmation */
                    ui_state.edit_list_index = ui_state.menu_selected;
                    state.ui_screen = SETTINGS_TETRA_LIST_DELETE;
                }
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(SETTINGS_TETRA);
                break;
            case SETTINGS_TETRA_LIST_DELETE:
                if (msg.keys & KEY_ENTER)
                {
                    uint8_t li = ui_state.edit_list_index;
                    memset(&state.tetra_lists[li], 0,
                           sizeof(state.tetra_lists[li]));
                    nvm_writeTetraLists(state.tetra_lists);
                    /* Clear VFO A/B refs to this list */
                    if (state.channel.tetra.list_index == li + 1)
                    {
                        state.channel.tetra.list_index = 0;
                        state.channel.tetra.listen_all = 1;
                        *sync_rtx = true;
                    }
                    if (state.dw_channel.tetra.list_index == li + 1)
                    {
                        state.dw_channel.tetra.list_index = 0;
                        state.dw_channel.tetra.listen_all = 1;
                        nvm_writeDwChannelData(&state.dw_channel);
                    }
                    ui_state.menu_selected = li;
                    state.ui_screen = SETTINGS_TETRA_LISTS;
                }
                else if (msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected = ui_state.edit_list_index;
                    state.ui_screen = SETTINGS_TETRA_LISTS;
                }
                break;
            case SETTINGS_TETRA_LIST_EDIT:
            {
                const uint8_t n_items = TETRA_GROUP_MAX + 1;
                uint8_t li = ui_state.edit_list_index;

                if (ui_state.edit_mode && ui_state.menu_selected == 0)
                {
                    if (msg.keys & KEY_ENTER)
                    {
                        _ui_textInputConfirm(ui_state.new_list_name);
                        memset(state.tetra_lists[li].name, 0,
                               TETRA_LIST_NAME_SIZE);
                        strncpy(state.tetra_lists[li].name,
                                ui_state.new_list_name,
                                TETRA_LIST_NAME_SIZE - 1);
                        nvm_writeTetraLists(state.tetra_lists);
                        ui_state.edit_mode = false;
                    }
                    else if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                        _ui_textInputDel(ui_state.new_list_name);
                    else if (input_isCharPressed(msg))
                        _ui_textInputKeypad(ui_state.new_list_name,
                                            TETRA_LIST_NAME_SIZE - 1,
                                            msg, false);
                }
                else if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(n_items);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(n_items);
                else if(msg.keys & KEY_ENTER)
                {
                    if (ui_state.menu_selected == 0)
                    {
                        ui_state.edit_mode = true;
                        _ui_textInputReset(ui_state.new_list_name,
                                           sizeof(ui_state.new_list_name));
                        strncpy(ui_state.new_list_name,
                                state.tetra_lists[li].name,
                                TETRA_LIST_NAME_SIZE - 1);
                        ui_state.input_position =
                            (uint8_t)strnlen(ui_state.new_list_name,
                                             TETRA_LIST_NAME_SIZE);
                        if (ui_state.input_position > 0)
                            ui_state.input_position -= 1;
                    }
                    else
                    {
                        uint8_t gi = ui_state.menu_selected - 1;
                        if (state.tetra_groups[gi].gssi != 0)
                        {
                            state.tetra_lists[li].mask ^= (uint16_t)(1u << gi);
                            nvm_writeTetraLists(state.tetra_lists);
                            *sync_rtx = true;
                        }
                    }
                }
                else if(msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected = ui_state.edit_list_index;
                    _ui_menuBack(SETTINGS_TETRA_LISTS);
                }
                break;
            }
#endif
#ifdef CONFIG_P25_RX
            /* OK turns the setting over; OpMode_P25 applies it. */
            case SETTINGS_P25:
                if (ui_state.edit_mode)
                {
                    _ui_p25SettingsEdit(msg, sync_rtx);
                    break;
                }
                if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(P25_S_NUM);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(P25_S_NUM);
                else if ((msg.keys & KEY_ENTER) &&
                         ui_state.menu_selected >= P25_S_NAC)
                {
                    /* Typed, or Up/Down; Enter or Esc ends */
                    const channel_t *pch = dual_watch_focus_channel();

                    if (pch->mode == OPMODE_P25)
                    {
                        ui_state.edit_mode = true;
                        _ui_numEditBegin(
                            ui_state.menu_selected == P25_S_NAC
                                ? ((pch->nxdn_src <= 0xFFFu) ? pch->nxdn_src
                                                             : 0)
                                : (pch->dpmr_called & 0xFFFFu));
                    }
                }
                else if (input_isNumberPressed(msg) && !msg.long_press &&
                         ui_state.menu_selected >= P25_S_NAC &&
                         dual_watch_focus_channel()->mode == OPMODE_P25)
                {
                    /* A digit on the NAC or the talkgroup starts typing */
                    const channel_t *pch = dual_watch_focus_channel();

                    ui_state.edit_mode = true;
                    _ui_numEditBegin(
                        ui_state.menu_selected == P25_S_NAC
                            ? ((pch->nxdn_src <= 0xFFFu) ? pch->nxdn_src : 0)
                            : (pch->dpmr_called & 0xFFFFu));
                    _ui_p25SettingsEdit(msg, sync_rtx);
                }
                else if (msg.keys & KEY_ENTER)
                {
                    if (ui_state.menu_selected == 0)
                        state.settings.p25NoFollow =
                            !state.settings.p25NoFollow;
                    else if (ui_state.menu_selected == 1)
                        state.settings.p25HideEnc = !state.settings.p25HideEnc;
                    else if (ui_state.menu_selected == 2)
                        state.settings.p25Listed = !state.settings.p25Listed;
                    *sync_rtx = true;
                }
                else if (msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected =
                        (uint8_t) _ui_dvMenuIndex(DV_KIND_P25);
                    state.ui_screen = SETTINGS_DIGITAL;
                }
                break;
#endif
#ifdef CONFIG_DMR
            case SETTINGS_DMR:
                /* The DMR ID is the identity's (Settings > Digital). */
                if (ui_state.edit_mode)
                {
                    _ui_dmrSettingsEdit(msg, sync_rtx);
                    break;
                }
                if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(DMR_S_NUM);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(DMR_S_NUM);
                else if (msg.keys & KEY_ENTER)
                {
                    channel_t *fch = dual_watch_focus_channel();

                    switch (ui_state.menu_selected)
                    {
                        case DMR_S_MONI_CC:
                            state.dmr.moni_cc = !state.dmr.moni_cc;
                            nvm_writeDmrConfig(&state.dmr);
                            *sync_rtx = true;
                            break;
                        case DMR_S_MONI_TG:
                            state.dmr.moni_tg = !state.dmr.moni_tg;
                            nvm_writeDmrConfig(&state.dmr);
                            *sync_rtx = true;
                            break;
                        case DMR_S_MONI_TS:
                            /* 3 on, 0 off (old 1/2, a slot, read off) */
                            state.settings.dmrSlotFilter =
                                (state.settings.dmrSlotFilter == 3) ? 0 : 3;
                            *sync_rtx = true;
                            break;
                        case DMR_S_TS:
                            if (fch->mode != OPMODE_DMR)
                                break;
                            fch->nxdn_96 =
                                (uint8_t) (_ui_dmrFlags(fch) ^ 0x20u);
                            _ui_focusChannelChanged(fch, sync_rtx);
                            break;
                        case DMR_S_RX_LIST:
                            /* None, then the 8 lists */
                            if (fch->mode != OPMODE_DMR)
                                break;
                            fch->nxdn_ran = (uint8_t) ((fch->nxdn_ran <
                                                        DMR_LIST_MAX)
                                                           ? fch->nxdn_ran + 1
                                                           : 0);
                            _ui_focusChannelChanged(fch, sync_rtx);
                            break;
                        case DMR_S_CC:
                        case DMR_S_TG:
                            /* Typed, or Up/Down; Enter or Esc ends */
                            if (fch->mode != OPMODE_DMR)
                                break;
                            ui_state.edit_mode = true;
                            _ui_numEditBegin(
                                ui_state.menu_selected == DMR_S_CC
                                    ? (uint32_t) (_ui_dmrFlags(fch) & 15u)
                                    : (uint32_t) (fch->dpmr_called &
                                                  DMR_ID_MAX));
                            break;
                        case DMR_S_CONTACTS:
                            ui_state.menu_selected = 0;
                            state.ui_screen = SETTINGS_DMR_CONTACTS;
                            break;
                        case DMR_S_LISTS:
                            ui_state.menu_selected = 0;
                            state.ui_screen = SETTINGS_DMR_LISTS;
                            break;
                        case DMR_S_RPT_TIME:
                        {
                            /* 0, 5 ... 55 ms, stored + 1 (0 the default) */
                            uint8_t v = state.dmr.rpt_timing;
                            unsigned ms = (v == 0)
                                              ? DMR_RPT_TIMING_DEFAULT_MS
                                              : (v - 1u) * 5u;

                            ms = (ms + 5u) % 60u;
                            state.dmr.rpt_timing = (uint8_t)(ms / 5u + 1u);
                            nvm_writeDmrConfig(&state.dmr);
                            break;
                        }
                        case DMR_S_TS_GATE:
                        {
                            /* Off, 0, 2 ... 58 ms, Off (0xFF is off) */
                            uint8_t v = state.dmr.ts_gate;

                            if (v >= DMR_TS_GATE_MAX)
                                v = 0;
                            else
                                v++;
                            state.dmr.ts_gate = v;
                            nvm_writeDmrConfig(&state.dmr);
                            break;
                        }
                        case DMR_S_HOLD:
                        {
                            /* 2, 3, 5, 8, 10, 15, 20, 30 s, Off, 2 s... */
                            static const uint8_t steps[] = { 2,  3,  5,  8,
                                                             10, 15, 20, 30 };
                            uint32_t s =
                                dmr_hold_ms(state.settings.dmrHold) / 1000u;
                            uint8_t v = DMR_HOLD_OFF;

                            if (s == 0)
                                v = steps[0];
                            for (size_t i = 0; s != 0 && i < sizeof(steps);
                                 i++)
                                if (steps[i] > s) {
                                    v = steps[i];
                                    break;
                                }
                            state.settings.dmrHold = v;
                            *sync_rtx = true;
                            break;
                        }
                        case DMR_S_OTHER_TS:
                            state.settings.dmrOtherTsOff =
                                !state.settings.dmrOtherTsOff;
                            break;
                    }
                }
                else if (msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected =
                        (uint8_t) _ui_dvMenuIndex(DV_KIND_DMR);
                    state.ui_screen = SETTINGS_DIGITAL;
                }
                break;
            case SETTINGS_DMR_CONTACTS:
                if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(DMR_CONTACT_MAX);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(DMR_CONTACT_MAX);
                else if (msg.keys & KEY_ENTER)
                {
                    ui_state.edit_list_index = ui_state.menu_selected;
                    ui_state.menu_selected = 0;
                    ui_state.edit_mode = false;
                    state.ui_screen = SETTINGS_DMR_CONTACT_EDIT;
                }
                else if (msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected = DMR_S_CONTACTS;
                    state.ui_screen = SETTINGS_DMR;
                }
                break;
            case SETTINGS_DMR_CONTACT_EDIT:
            {
                dmrEntry_t *c = &state.dmr.contacts[ui_state.edit_list_index];

                if (ui_state.edit_mode && ui_state.menu_selected == 0)
                {
                    if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                        ui_state.new_offset /= 10;
                    else if (msg.keys & KEY_ENTER)
                    {
                        if (ui_state.new_offset == 0)
                            memset(c, 0, sizeof(*c));
                        else
                        {
                            bool priv = (c->id & DMR_CONTACT_PRIVATE) != 0;

                            c->id = ui_state.new_offset |
                                    (priv ? DMR_CONTACT_PRIVATE : 0u);
                            if (c->name[0] == '\0')
                                sniprintf(c->name, DMR_NAME_SIZE,
                                          priv ? "ID%lu" : "TG%lu",
                                          (unsigned long) ui_state.new_offset);
                        }
                        nvm_writeDmrConfig(&state.dmr);
                        ui_state.edit_mode = false;
                        *sync_rtx = true;
                    }
                    else if (input_isNumberPressed(msg))
                        _ui_dmrIdDigit(msg);
                }
                else if (ui_state.edit_mode && ui_state.menu_selected == 2)
                {
                    if (msg.keys & KEY_ENTER)
                    {
                        _ui_textInputConfirm(ui_state.new_channel_name);
                        memset(c->name, 0, DMR_NAME_SIZE);
                        if (ui_state.new_channel_name[0] != '_')
                            strncpy(c->name, ui_state.new_channel_name,
                                    DMR_NAME_SIZE - 1);
                        nvm_writeDmrConfig(&state.dmr);
                        ui_state.edit_mode = false;
                        *sync_rtx = true;
                    }
                    else if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                        _ui_textInputDel(ui_state.new_channel_name);
                    else if (input_isCharPressed(msg))
                        _ui_textInputKeypad(ui_state.new_channel_name,
                                            DMR_NAME_SIZE - 1, msg, false);
                }
                else if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(4);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(4);
                else if (msg.keys & KEY_ENTER)
                {
                    switch (ui_state.menu_selected)
                    {
                        case 0:
                            ui_state.edit_mode = true;
                            ui_state.new_offset = 0;
                            break;
                        case 1:
                            /* Group / private, once the ID is set */
                            if ((c->id & DMR_ID_MAX) != 0)
                            {
                                c->id ^= DMR_CONTACT_PRIVATE;
                                nvm_writeDmrConfig(&state.dmr);
                                *sync_rtx = true;
                            }
                            break;
                        case 2:
                            if (c->id == 0)
                                break;
                            ui_state.edit_mode = true;
                            _ui_textInputReset(ui_state.new_channel_name,
                                               sizeof(ui_state.new_channel_name));
                            if (c->name[0] != '\0')
                            {
                                strncpy(ui_state.new_channel_name, c->name,
                                        DMR_NAME_SIZE - 1);
                                _ui_textInputResume(ui_state.new_channel_name);
                            }
                            break;
                        case 3:
                        {
                            uint8_t ci = ui_state.edit_list_index;

                            memset(c, 0, sizeof(*c));
                            for (uint8_t i = 0; i < DMR_LIST_MAX; i++)
                                state.dmr.lists[i].mask &= ~(1ul << ci);
                            nvm_writeDmrConfig(&state.dmr);
                            *sync_rtx = true;
                            ui_state.menu_selected = ci;
                            state.ui_screen = SETTINGS_DMR_CONTACTS;
                            break;
                        }
                    }
                }
                else if (msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected = ui_state.edit_list_index;
                    state.ui_screen = SETTINGS_DMR_CONTACTS;
                }
                break;
            }
            case SETTINGS_DMR_LISTS:
                if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(DMR_LIST_MAX);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(DMR_LIST_MAX);
                else if (msg.keys & KEY_ENTER)
                {
                    dmrRxList_t *l = &state.dmr.lists[ui_state.menu_selected];

                    ui_state.edit_list_index = ui_state.menu_selected;
                    if (l->name[0] == '\0')
                    {
                        sniprintf(l->name, DMR_NAME_SIZE, "List %u",
                                  ui_state.edit_list_index + 1);
                        nvm_writeDmrConfig(&state.dmr);
                    }
                    ui_state.menu_selected = 0;
                    ui_state.edit_mode = false;
                    state.ui_screen = SETTINGS_DMR_LIST_EDIT;
                }
                else if (msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected = DMR_S_LISTS;
                    state.ui_screen = SETTINGS_DMR;
                }
                break;
            case SETTINGS_DMR_LIST_EDIT:
            {
                /* Name, the 32 contacts, then Delete. */
                const uint8_t n_items = DMR_CONTACT_MAX + 2;
                dmrRxList_t *l = &state.dmr.lists[ui_state.edit_list_index];

                if (ui_state.edit_mode && ui_state.menu_selected == 0)
                {
                    if (msg.keys & KEY_ENTER)
                    {
                        _ui_textInputConfirm(ui_state.new_list_name);
                        memset(l->name, 0, DMR_NAME_SIZE);
                        if (ui_state.new_list_name[0] != '_')
                            strncpy(l->name, ui_state.new_list_name,
                                    DMR_NAME_SIZE - 1);
                        nvm_writeDmrConfig(&state.dmr);
                        ui_state.edit_mode = false;
                    }
                    else if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                        _ui_textInputDel(ui_state.new_list_name);
                    else if (input_isCharPressed(msg))
                        _ui_textInputKeypad(ui_state.new_list_name,
                                            DMR_NAME_SIZE - 1, msg, false);
                }
                else if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(n_items);
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(n_items);
                else if (msg.keys & KEY_ENTER)
                {
                    if (ui_state.menu_selected == 0)
                    {
                        ui_state.edit_mode = true;
                        _ui_textInputReset(ui_state.new_list_name,
                                           sizeof(ui_state.new_list_name));
                        strncpy(ui_state.new_list_name, l->name,
                                DMR_NAME_SIZE - 1);
                        _ui_textInputResume(ui_state.new_list_name);
                    }
                    else if (ui_state.menu_selected == n_items - 1)
                    {
                        memset(l, 0, sizeof(*l));
                        nvm_writeDmrConfig(&state.dmr);
                        *sync_rtx = true;
                        ui_state.menu_selected = ui_state.edit_list_index;
                        state.ui_screen = SETTINGS_DMR_LISTS;
                    }
                    else
                    {
                        uint8_t ci = ui_state.menu_selected - 1;
                        uint32_t id = state.dmr.contacts[ci].id;

                        /* Only talkgroups go in a receive list. */
                        if (id != 0 && (id & DMR_CONTACT_PRIVATE) == 0)
                        {
                            l->mask ^= 1ul << ci;
                            nvm_writeDmrConfig(&state.dmr);
                            *sync_rtx = true;
                        }
                    }
                }
                else if (msg.keys & KEY_ESC)
                {
                    ui_state.menu_selected = ui_state.edit_list_index;
                    state.ui_screen = SETTINGS_DMR_LISTS;
                }
                break;
            }
#endif
            case MENU_CHANNEL_EDIT:
            {
                channel_t *ech = &ui_state.edit_channel;
                uint32_t ce_nv, ce_min, ce_max;
                uint8_t nfields = _ui_channelEditFieldCount(ech);
                uint8_t field = _ui_channelEditFieldId(ech,
                                                      ui_state.menu_selected);

                if (ui_state.edit_mode && field == CE_LABEL)
                {
                    if (msg.keys & KEY_ENTER)
                    {
                        _ui_textInputConfirm(ui_state.new_channel_name);
                        memset(ech->name, 0, sizeof(ech->name));
                        strncpy(ech->name, ui_state.new_channel_name,
                                CH_LABEL_MAX);
                        ui_state.edit_mode = false;
                    }
                    else if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                        _ui_textInputDel(ui_state.new_channel_name);
                    else if (input_isCharPressed(msg))
                        _ui_textInputKeypad(ui_state.new_channel_name,
                                            CH_LABEL_MAX, msg, false);
                }
                else if (ui_state.edit_mode &&
                         (field == CE_RX_FREQ || field == CE_TX_FREQ))
                {
                    if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                    {
                        ui_state.input_position = 0;
                        ui_state.new_rx_frequency = 0;
                    }
                    else if (msg.keys & KEY_ENTER)
                    {
                        /*
                         * As on the VFO: the digits typed so far, the
                         * missing ones being zeros. Nothing typed keeps
                         * the old frequency.
                         */
                        if (ui_state.input_position > 0 &&
                            _ui_freq_check_limits(ui_state.new_rx_frequency))
                        {
                            if (field == CE_RX_FREQ)
                                ech->rx_frequency = ui_state.new_rx_frequency;
                            else
                                ech->tx_frequency = ui_state.new_rx_frequency;
                        }
                        ui_state.edit_mode = false;
                    }
                    else if (input_isNumberPressed(msg))
                    {
                        uint8_t number = input_getPressedNumber(msg);

                        ui_state.input_position++;
                        ui_state.input_number = number;
                        ui_state.new_rx_frequency =
                            _ui_freq_add_digit(ui_state.new_rx_frequency,
                                               ui_state.input_position,
                                               number);
                        if (ui_state.input_position >= _ui_freq_digits() &&
                            _ui_freq_check_limits(ui_state.new_rx_frequency))
                        {
                            if (field == CE_RX_FREQ)
                                ech->rx_frequency = ui_state.new_rx_frequency;
                            else
                                ech->tx_frequency = ui_state.new_rx_frequency;
                            ui_state.edit_mode = false;
                        }
                    }
                }
                else if (ui_state.edit_mode && _ui_ceIsList(field))
                {
                    int step = 1;
                    uint32_t nv, nmin, nmax;
                    int r = NUM_KEY_OTHER;
                    bool num = _ui_ceNumField(ech, field, &nv, &nmin, &nmax);

                    /* Long press: 10 at a time, again while held */
                    if (msg.long_press && num &&
                        (field == CE_NXDN_RAN || field == CE_NXDN_SRC ||
                         field == CE_NXDN_DST || field == CE_YSF_RX ||
                         field == CE_YSF_TX || field == CE_DPMR_CALLED ||
                         field == CE_TETRA_GSSI))
                        step = NUM_LONG_STEP;
                    if (num)
                    {
                        r = _ui_numEditKey(msg, &nv, nmin, nmax, 10);
                        if (r == NUM_KEY_CHANGED || r == NUM_KEY_CANCEL)
                            _ui_ceSetNum(ech, field, nv);
                        if (r == NUM_KEY_DONE || r == NUM_KEY_CANCEL)
                            ui_state.edit_mode = false;
                    }
                    if (r != NUM_KEY_OTHER || (num && (msg.keys & KEY_ENTER)))
                    {
                        /* Typed, taken, put back, or under the minimum */
                    }
                    else if (msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)
                        _ui_ceListStep(ech, field, step);
                    else if (msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)
                        _ui_ceListStep(ech, field, -step);
                    else if (msg.keys & KEY_ENTER || msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    /*
                     * Another mode, another list of rows: stay on the field
                     * being edited.
                     */
                    if (field == CE_MODE || field == CE_ROAM)
                        ui_state.menu_selected =
                            _ui_channelEditFieldRow(ech, field);
                }
                else if (ui_state.edit_mode && _ui_ceIsDvText(field))
                {
                    uint8_t maxlen = 9;

                    if (field == CE_YSF_DEST)
                        maxlen = 10;
                    else if (field == CE_DPMR_OWN ||
                             field == CE_DPMR_CALLED)
                        maxlen = 8;
                    else if (field == CE_P25_NAC)
                        maxlen = 3;
                    else if (field == CE_DSTAR_UR ||
                             field == CE_DSTAR_RPT1 ||
                             field == CE_DSTAR_RPT2)
                        maxlen = 8;
                    else if (field == CE_YSF_DEV)
                        maxlen = 4;
                    if (msg.keys & KEY_ENTER)
                    {
                        _ui_ceApplyText(ech, field);
                        ui_state.edit_mode = false;
                    }
                    else if (msg.keys & KEY_ESC)
                        ui_state.edit_mode = false;
                    else if (msg.keys & KEY_F2)
                        _ui_textInputDel(ui_state.new_callsign);
                    else if ((field == CE_DPMR_OWN ||
                              field == CE_DPMR_CALLED) &&
                             input_isNumberPressed(msg))
                        _ui_numInputDigit(ui_state.new_callsign, maxlen,
                                          input_getPressedNumber(msg));
                    else if (input_isCharPressed(msg))
                        _ui_textInputKeypad(ui_state.new_callsign, maxlen,
                                            msg, true);
                }
                else if (!ui_state.edit_mode && !msg.long_press &&
                         input_isNumberPressed(msg) && _ui_ceIsList(field) &&
                         _ui_ceNumField(ech, field, &ce_nv, &ce_min,
                                        &ce_max))
                {
                    /* A digit on a numeric row starts typing it */
                    ui_state.edit_mode = true;
                    _ui_numEditBegin(ce_nv);
                    if (_ui_numEditKey(msg, &ce_nv, ce_min, ce_max, 10) ==
                        NUM_KEY_CHANGED)
                        _ui_ceSetNum(ech, field, ce_nv);
                }
                else if (msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                {
                    if (ui_state.edit_mode)
                    {
                        switch (field)
                        {
                            case CE_RX_FREQ: {
                                freq_t rx = ech->rx_frequency;
                                freq_t prev = rx;

                                if (_ui_step_one(&rx, -1)) {
                                    ech->rx_frequency = rx;
                                    _ui_airband_entered(ech, prev, false);
                                }
                                break;
                            }
                            case CE_TX_FREQ: {
                                freq_t tx = ech->tx_frequency;

                                if (_ui_step_one(&tx, -1))
                                    ech->tx_frequency = tx;
                                break;
                            }
                            case CE_M17_CAN:
                                ech->m17.txCan = (ech->m17.txCan + 15) % 16;
                                ech->m17.rxCan = ech->m17.txCan;
                                break;
                            case CE_TETRA_LIST:
#ifdef CONFIG_TETRA
                                if (ech->tetra.list_index == 0)
                                {
                                    ech->tetra.list_index = TETRA_LIST_MAX;
                                    ech->tetra.listen_all = 0;
                                }
                                else
                                {
                                    ech->tetra.list_index--;
                                    if (ech->tetra.list_index == 0)
                                        ech->tetra.listen_all = 1;
                                }
#endif
                                break;
                            default:
                                break;
                        }
                    }
                    else
                        _ui_menuUp(nfields);
                }
                else if (msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                {
                    if (ui_state.edit_mode)
                    {
                        switch (field)
                        {
                            case CE_RX_FREQ: {
                                freq_t rx = ech->rx_frequency;
                                freq_t prev = rx;

                                if (_ui_step_one(&rx, +1)) {
                                    ech->rx_frequency = rx;
                                    _ui_airband_entered(ech, prev, false);
                                }
                                break;
                            }
                            case CE_TX_FREQ: {
                                freq_t tx = ech->tx_frequency;

                                if (_ui_step_one(&tx, +1))
                                    ech->tx_frequency = tx;
                                break;
                            }
                            case CE_M17_CAN:
                                ech->m17.txCan = (ech->m17.txCan + 1) % 16;
                                ech->m17.rxCan = ech->m17.txCan;
                                break;
                            case CE_TETRA_LIST:
#ifdef CONFIG_TETRA
                                ech->tetra.list_index =
                                    (ech->tetra.list_index + 1) %
                                    (TETRA_LIST_MAX + 1);
                                ech->tetra.listen_all =
                                    (ech->tetra.list_index == 0);
#endif
                                break;
                            default:
                                break;
                        }
                    }
                    else
                        _ui_menuDown(nfields);
                }
                else if (msg.keys & KEY_ENTER)
                {
                    switch (field)
                    {
                        case CE_LABEL:
                            ui_state.edit_mode = true;
                            _ui_textInputReset(ui_state.new_channel_name,
                                               sizeof(ui_state.new_channel_name));
                            strncpy(ui_state.new_channel_name, ech->name,
                                    CH_LABEL_MAX);
                            /* Cursor after the last character: keys add. */
                            _ui_textInputResume(ui_state.new_channel_name);
                            break;
                        case CE_RX_FREQ:
                        case CE_TX_FREQ:
                            ui_state.edit_mode = true;
                            ui_state.input_position = 0;
                            ui_state.input_number = 0;
                            ui_state.new_rx_frequency = 0;
                            break;
                        case CE_M17_CAN:
                        case CE_M17_DEST:
                        case CE_TETRA_LIST:
                        case CE_MODE:
                            ui_state.edit_mode = !ui_state.edit_mode;
                            if (ui_state.edit_mode && field == CE_M17_CAN)
                                _ui_numEditBegin(ech->m17.txCan);
                            break;
                        case CE_BANKS:
                            ui_bnk.chk_pos = 0;
                            ui_bnk.ce_row = ui_state.menu_selected;
                            state.ui_screen = MENU_CE_BANKS;
                            break;
                        case CE_SKIP:
                            ui_bnk.ce_skip = !ui_bnk.ce_skip;
                            break;
                        default:
                            if (_ui_ceIsDvText(field))
                            {
                                ui_state.edit_mode = true;
                                _ui_ceLoadText(ech, field);
                            }
                            else if (_ui_ceIsList(field))
                            {
                                uint32_t nv, nmin, nmax;

                                ui_state.edit_mode = !ui_state.edit_mode;
                                if (ui_state.edit_mode &&
                                    _ui_ceNumField(ech, field, &nv, &nmin,
                                                   &nmax))
                                    _ui_numEditBegin(nv);
                            }
                            break;
                        case CE_SAVE:
                            _ui_commitEditChannel(sync_rtx);
                            break;
                    }
                }
                else if (msg.keys & KEY_ESC)
                {
                    if (ui_state.edit_mode)
                        ui_state.edit_mode = false;
                    else
                    {
                        ui_state.menu_selected = ui_state.save_channel_index;
                        state.ui_screen = MENU_CHANNEL;
                    }
                }
                break;
            }
            case MENU_CHANNEL_SAVE:
                if(msg.keys & KEY_ENTER)
                {
                    _ui_commitSaveChannel();
                    *sync_rtx = true;
                }
                else if(msg.keys & KEY_ESC)
                {
                    ui_state.creating_channel = false;
                    state.ui_screen = MENU_CHANNEL;
                }
                else if (msg.keys & KEY_F2)
                    _ui_textInputDel(ui_state.new_channel_name);
                else if(msg.keys & KEY_UP || msg.keys & KEY_DOWN ||
                        msg.keys & KEY_LEFT || msg.keys & KEY_RIGHT)
                    _ui_textInputDel(ui_state.new_channel_name);
                else if(input_isCharPressed(msg))
                    _ui_textInputKeypad(ui_state.new_channel_name,
                                        CH_LABEL_MAX, msg, false);
                break;
            case MENU_CHANNEL_DELETE:
                if(msg.keys & KEY_ENTER)
                {
                    channel_t dummy = { 0 };
                    uint16_t idx = ui_state.save_channel_index;

                    cps_deleteChannel(dummy, idx);
#ifdef UI_OWN_BANKS
                    /* A channel made later in the slot starts afresh. */
                    scan_banks_forget(&state.scan_banks, idx);
                    nvm_writeScanBanks(&state.scan_banks);
#endif
                    /* The channel on air is gone: the radio goes to VFO. */
                    if (state.channel_is_mem && state.channel_index == idx)
                    {
                        state.channel = state.vfo_channel;
                        state.channel_is_mem = false;
                        state.tuner_mode = VFO;
                        *sync_rtx = true;
                    }
                    /* Stay in the list, on the next row (else the one before). */
                    state.ui_screen = delete_return;
                    if (delete_return == MENU_CHANNEL)
                        ui_state.menu_selected = _ui_rowAfterDelete(idx);
                    else
                        ui_state.menu_selected = 0;
                }
                else if(msg.keys & KEY_ESC)
                {
                    state.ui_screen = delete_return;
                }
                break;
            case SETTINGS_ACCESSIBILITY:
                if(msg.keys & KEY_LEFT || (ui_state.edit_mode &&
                   (msg.keys & KEY_DOWN || msg.keys & KNOB_LEFT)))
                {
                    switch(ui_state.menu_selected)
                    {
                        case A_MACRO_LATCH:
                            _ui_changeMacroLatch(false);
                            break;
                        case A_LEVEL:
                            _ui_changeVoiceLevel(-1);
                            break;
                        case A_PHONETIC:
                            _ui_changePhoneticSpell(false);
                            break;
                        default:
                            state.ui_screen = SETTINGS_ACCESSIBILITY;
                    }
                }
                else if(msg.keys & KEY_RIGHT || (ui_state.edit_mode &&
                        (msg.keys & KEY_UP || msg.keys & KNOB_RIGHT)))
                {
                    switch(ui_state.menu_selected)
                    {
                        case A_MACRO_LATCH:
                            _ui_changeMacroLatch(true);
                            break;
                        case A_LEVEL:
                            _ui_changeVoiceLevel(1);
                            break;
                        case A_PHONETIC:
                            _ui_changePhoneticSpell(true);
                            break;
                        default:
                            state.ui_screen = SETTINGS_ACCESSIBILITY;
                    }
                }
                else if(msg.keys & KEY_UP || msg.keys & KNOB_LEFT)
                    _ui_menuUp(settings_accessibility_num);
                else if(msg.keys & KEY_DOWN || msg.keys & KNOB_RIGHT)
                    _ui_menuDown(settings_accessibility_num);
                else if(msg.keys & KEY_ENTER)
                    ui_state.edit_mode = !ui_state.edit_mode;
                else if(msg.keys & KEY_ESC)
                    _ui_menuBack(MENU_SETTINGS);
                break;
            case SETTINGS_RESET2DEFAULTS:
                if(! ui_state.edit_mode){
                    //require a confirmation ENTER, then another
                    //edit_mode is slightly misused to allow for this
                    if(msg.keys & KEY_ENTER)
                    {
                        ui_state.edit_mode = true;
                    }
                    else if(msg.keys & KEY_ESC)
                    {
                        _ui_menuBack(MENU_SETTINGS);
                    }
                } else {
                    if(msg.keys & KEY_ENTER)
                    {
                        ui_state.edit_mode = false;
                        state_resetSettingsAndVfo();
                        _ui_menuBack(MENU_SETTINGS);
                    }
                    else if(msg.keys & KEY_ESC)
                    {
                        ui_state.edit_mode = false;
                        _ui_menuBack(MENU_SETTINGS);
                    }
                }
                break;
            case MAIN_CLOSE_CALL:
                _ui_closeCallEvent(msg, sync_rtx);
                break;
            case MAIN_SPECTRUM:
                /*
                 * Menu/OK leaves on the centre, Esc where it started,
                 * 5 undoes everything, P1/P2 columns, 1/3 one column,
                 * 4/6 the jump, 7/9 zoom, 2/8 vertical scale, # listen,
                 * 0 spectrum / waterfall / both.
                 */
                if (msg.keys & KEY_F1)
                    f1Handled = true;
                /*
                 * * short: set the squelch bar, * long: show or hide it.
                 * Short acts on release, so a long press does only its
                 * own action.
                 */
                if (msg.long_press && msg.keys == KEY_STAR)
                {
                    spec_star_armed = false;
                    ui_state.spec_sql_edit = false;
                    state.settings.specSqlOn = !state.settings.specSqlOn;
                    _ui_specSqlApply();
                    break;
                }
                if (msg.keys == KEY_STAR)
                {
                    spec_star_armed = true;
                    break;
                }
                if (spec_star_armed && !(msg.keys & KEY_STAR))
                {
                    spec_star_armed = false;
                    if (msg.keys == 0)
                    {
                        ui_state.spec_sql_edit = !ui_state.spec_sql_edit;
                        if (ui_state.spec_sql_edit &&
                            !state.settings.specSqlOn)
                            _ui_specSqlMove(0);
                        spec_sql_tick = now;
                        break;
                    }
                }
                if (ui_state.spec_sql_edit && msg.keys != 0 &&
                    !msg.long_press)
                {
                    int db = 0;

                    spec_sql_tick = now;
                    if (msg.keys & (KEY_3 | KEY_UP | KEY_RIGHT |
                                    KNOB_RIGHT))
                        db = 1;
                    else if (msg.keys & (KEY_1 | KEY_DOWN | KEY_LEFT |
                                         KNOB_LEFT))
                        db = -1;
                    else if (msg.keys & KEY_2)
                        db = 5;
                    else if (msg.keys & KEY_8)
                        db = -5;
                    if (db != 0)
                    {
                        _ui_specSqlMove(db);
                        break;
                    }
                    if (msg.keys & KEY_HASH)
                    {
                        /* # removes the bar: back to the plain sweep. */
                        state.settings.specSqlOn = 0;
                        _ui_specSqlApply();
                        ui_state.spec_sql_edit = false;
                        break;
                    }
                    if (msg.keys & (KEY_ESC | KEY_ENTER))
                    {
                        ui_state.spec_sql_edit = false;
                        break;
                    }
                    /* Any other key: done, and the key does its job. */
                    ui_state.spec_sql_edit = false;
                }
                if (msg.keys & KEY_ESC)
                {
                    _ui_leaveSpectrum(sync_rtx, false);
                }
                else if (msg.keys & KEY_ENTER)
                {
                    /*
                     * Held by the squelch bar on another column: OK
                     * keeps the frequency (or the channel) heard.
                     */
                    if (spectrum_is_auto_hold())
                    {
                        int k = (int)spectrum_hold_index() -
                                (int)(spectrum_bin_count() / 2);

                        if (k != 0)
                            _ui_spectrumMove(k);
                    }
                    _ui_leaveSpectrum(sync_rtx, true);
                }
                else if (msg.long_press)
                {
                    /* 4/6 held: jump now, then repeat (status tick). */
                    if (spec_fkey != 0 && (msg.keys & spec_fkey) &&
                        !spec_fkey_long)
                    {
                        _ui_spectrumMove((spec_fkey == KEY_6 ? 1 : -1) *
                                         _ui_spectrum_jump());
                        spec_fkey_long = true;
                        spec_fkey_tick = now;
                    }
                }
                else if (msg.keys & KEY_HASH)
                {
                    spectrum_set_hold(!spectrum_is_hold());
                }
                else if (msg.keys & KEY_5)
                {
                    _ui_resetSpectrum();
                }
                else if (msg.keys & (KEY_F1 | KEY_F2))
                {
                    _ui_spectrumColumns((msg.keys & KEY_F2) != 0);
                }
                else if (msg.keys & (KEY_3 | KEY_UP | KEY_RIGHT |
                                     KNOB_RIGHT))
                {
                    _ui_spectrumMove(+1);
                }
                else if (msg.keys & (KEY_1 | KEY_DOWN | KEY_LEFT |
                                     KNOB_LEFT))
                {
                    _ui_spectrumMove(-1);
                }
                else if (msg.keys & (KEY_4 | KEY_6))
                {
                    if (spec_fkey == 0)
                    {
                        spec_fkey = (msg.keys & KEY_6) ? KEY_6 : KEY_4;
                        spec_fkey_long = false;
                    }
                }
                else if (msg.keys & (KEY_7 | KEY_9))
                {
                    /* Zoom: no meaning between memory channels. */
                    if (!ui_state.spec_mem)
                    {
                        if (msg.keys & KEY_7)
                            spectrum_step_down();
                        else
                            spectrum_step_up();
                    }
                }
                else if (msg.keys & (KEY_2 | KEY_8))
                {
                    _ui_spectrumRange((msg.keys & KEY_2) != 0);
                }
                else if (msg.keys & KEY_0)
                {
                    _ui_spectrumView(true);
                }
                /* Release of 4/6: a short press jumps once. */
                if (spec_fkey != 0 && !(msg.keys & spec_fkey))
                {
                    if (!spec_fkey_long && state.ui_screen == MAIN_SPECTRUM)
                        _ui_spectrumMove((spec_fkey == KEY_6 ? 1 : -1) *
                                         _ui_spectrum_jump());
                    spec_fkey = 0;
                    spec_fkey_long = false;
                }
                break;
#ifdef CONFIG_MESSAGES
            // Messages inbox list, detail view and compose form
            case MESSAGES_LIST:
                (void) _ui_rowRepeat();
                _ui_fsmMessagesList(&ui_state, msg);
                break;
            case MESSAGES_DETAIL:
                _ui_fsmMessagesDetail(&ui_state, msg);
                break;
            case MESSAGES_COMPOSE:
                _ui_fsmMessagesCompose(&ui_state, msg);
                break;
#endif
        }

        /*
         * Enable Tx only on MAIN_VFO / MAIN_MEM, or in an app that keys
         * the PA itself (KISS TNC). Menus and other screens keep TX off.
         */
        bool inMemOrVfo = (state.ui_screen == MAIN_VFO) ||
                          (state.ui_screen == MAIN_MEM);
        bool appMayTx = false;
#ifdef CONFIG_APPS
        appMayTx = (state.ui_screen == APP_RUN) &&
                   (app_host_flags() & OAPP_F_TX) != 0;
#endif
        if ((macro_menu == true) ||
            ((inMemOrVfo == false) && !appMayTx &&
             (state.pttDisable == false)))
        {
            state.pttDisable = true;
            *sync_rtx = true;
        }

        /*
         * RX-only modes: never key the PA. Show a short popup when PTT is
         * pressed so the red TX LED is not expected to light.
         */
        {
            channel_t *fch = dual_watch_focus_channel();
            bool rx_only = !freq_mode_tx_allowed(fch->mode) ||
                           _ui_planOn(fch) != CHPLAN_OFF;

            if (rx_only && inMemOrVfo && !macro_menu)
            {
                if (!state.pttDisable)
                {
                    state.pttDisable = true;
                    *sync_rtx = true;
                }
                if (platform_getPttStatus() &&
                    ui_state.tx_prohibit_until == 0)
                    ui_state.tx_prohibit_until = getTick() + 1000;
            }
            if (ui_state.tx_prohibit_until != 0 &&
                getTick() >= ui_state.tx_prohibit_until)
                ui_state.tx_prohibit_until = 0;
        }
        if (!f1Handled && (msg.keys & KEY_F1) && (state.settings.vpLevel > vpBeep))
        {
            vp_replayLastPrompt();
        }
        else if ((priorUIScreen!=state.ui_screen) && state.settings.vpLevel > vpLow)
        {
            // When we switch to VFO or Channel screen, we need to announce it.
            // Likewise for information screens.
            // All other cases are handled as needed.
            vp_announceScreen(state.ui_screen);
        }
        // generic beep for any keydown if beep is enabled.
        // At vp levels higher than beep, keys will generate voice so no need
        // to beep or you'll get an unwanted click.
        if ((msg.keys &0xffff) && (state.settings.vpLevel == vpBeep))
            vp_beep(BEEP_KEY_GENERIC, SHORT_BEEP);
        // If we exit and re-enter the same menu, we want to ensure it speaks.
        if (msg.keys & KEY_ESC)
            _ui_reset_menu_anouncement_tracking();
    }
    else if(event.type == EVENT_STATUS)
    {
#ifdef CONFIG_GPS
        if ((state.ui_screen == MENU_GPS) &&
            (!vp_isPlaying()) &&
            (state.settings.vpLevel > vpLow) &&
            (!txOngoing && !rtx_rxSquelchOpen()))
        {// automatically read speed and direction changes only!
            enum vpGPSInfoFlags whatChanged = GetGPSDirectionOrSpeedChanged();
            if (whatChanged != vpGPSNone)
                vp_announceGPSInfo(whatChanged);
        }
#endif //            CONFIG_GPS

        bool newText = _ui_tetraNewText();
        if (txOngoing || _ui_rxWake() || newText ||
            (state.volume != last_state.volume))
        {
            _ui_exitStandby(now);
        }
        else if (state.ui_screen != MAIN_SPECTRUM &&
                 state.ui_screen != MAIN_CLOSE_CALL &&
                 _ui_checkStandby(now - last_event_tick))
        {
            _ui_enterStandby();
        }

        if (kbd_lit && _ui_timerElapsed(state.settings.kbd_timer,
                                        now - last_key_tick))
            _ui_setKbdLight(false);

        /*
         * Up/Down held on a numeric field or a VFO: the long press again,
         * once no key event waits (a key let go stops it first).
         */
        if (key_rep_keys != 0)
        {
            if (state.ui_screen != key_rep_screen)
                key_rep_keys = 0;
            else if ((now - key_rep_tick) >= key_rep_ms &&
                     evQueue_wrPos == evQueue_rdPos)
            {
                key_rep_tick = now;
                ui_pushEvent(EVENT_KBD, key_rep_msg);
            }
        }

        /* Up/Down held in a list: repeat the 15-row jump. */
        if (list_rep_key != 0)
        {
            if (state.ui_screen != list_rep_screen)
                list_rep_key = 0;
            else if ((now - list_rep_tick) >= LIST_REPEAT_MS)
            {
                _ui_listJump(list_rep_key == KEY_UP ? -1 : 1);
                list_rep_tick = now;
            }
        }

        /* Channel number typed on a main screen: load it once done. */
        if (num_in.pending &&
            (state.ui_screen != num_in.screen ||
             (num_in.plan ? !_ui_focusPlanVfo() : !_ui_focusIsMem())))
            _ui_numCancel();
        else if (num_in.pending && (now - num_in.tick) >= NUM_ENTRY_MS)
            _ui_numGoto(sync_rtx);

        /* Squelch bar setting closes by itself. */
        if (state.ui_screen == MAIN_SPECTRUM && ui_state.spec_sql_edit &&
            (now - spec_sql_tick) >= SPEC_SQL_EDIT_MS)
            ui_state.spec_sql_edit = false;

        /* 4/6 held in the spectrum: repeat the jump. */
        if (state.ui_screen == MAIN_SPECTRUM && spec_fkey != 0 &&
            spec_fkey_long && (now - spec_fkey_tick) >= SPEC_REPEAT_MS)
        {
            _ui_spectrumMove((spec_fkey == KEY_6 ? 1 : -1) *
                             _ui_spectrum_jump());
            spec_fkey_tick = now;
        }
    }
}

bool ui_updateGUI()
{
    /* A long channel label scrolls on the main screens. */
    if (!redraw_needed && !standby &&
        (last_state.ui_screen == MAIN_VFO ||
         last_state.ui_screen == MAIN_MEM) &&
        _ui_labelScrollDue())
        redraw_needed = true;
    /* Call time on the caller card, age of the last call heard. */
    if (!redraw_needed && !standby &&
        (last_state.ui_screen == MAIN_VFO ||
         last_state.ui_screen == MAIN_MEM) &&
        _ui_callCardDue())
        redraw_needed = true;
#ifdef CONFIG_APPS
    /* An app's screen: when it asks, and a few times a second. */
    if (!redraw_needed && !standby && last_state.ui_screen == APP_RUN &&
        app_host_redrawDue())
        redraw_needed = true;
#endif
    /* Scanning dots and the frequency shown at each MHz. */
    if (!redraw_needed && !standby &&
        (last_state.ui_screen == MAIN_VFO ||
         last_state.ui_screen == MAIN_MEM) &&
        _ui_scanAnimDue())
        redraw_needed = true;

    if(redraw_needed == false)
        return false;

    /* Busy channel: status redraws at 5 Hz at most, keys at once. */
    if (!redraw_key && last_state.ui_screen != MAIN_SPECTRUM &&
        (getTick() - last_draw_tick) < BUSY_REDRAW_MS &&
        (platform_getPttStatus() || dual_watch_rx_active()))
        return false;
    redraw_key = false;
    last_draw_tick = getTick();

    if(!layout_ready)
    {
        _ui_calculateLayout(&layout_full);
        _ui_slimLayout(&layout_slim, &layout_full);
        layout_ready = true;
    }
    /* Menus: the title in an 11 px bar, the rows moved up. */
    bool slim = _ui_slimScreen(last_state.ui_screen);
    layout = slim ? layout_slim : layout_full;
    // Draw current GUI page
    switch(last_state.ui_screen)
    {
        // VFO main screen
        case MAIN_VFO:
            _ui_drawMainVFO(&ui_state);
            break;
        // VFO frequency input screen
        case MAIN_VFO_INPUT:
            _ui_drawMainVFOInput(&ui_state);
            break;
        // MEM main screen
        case MAIN_MEM:
            _ui_drawMainMEM(&ui_state);
            break;
        // Top menu screen
        case MENU_TOP:
            _ui_drawMenuTop(&ui_state);
            break;
        // Zone menu screen
        case MENU_BANK:
            _ui_drawMenuBank(&ui_state);
            break;
        // Channel menu screen
        case MENU_CHANNEL:
            _ui_drawMenuChannel(&ui_state);
            break;
        // Contacts menu screen
        case MENU_CONTACTS:
#ifdef CONFIG_CONTACTS_DB
            ui_drawContactsList(ui_contacts.search[0] != '_'
                                ? ui_contacts.search : NULL);
#else
            _ui_drawMenuContacts(&ui_state);
#endif
            break;
#ifdef CONFIG_CONTACTS_DB
        case MENU_CONTACT_CARD:
            ui_drawContactCard();
            break;
        case MENU_CONTACT_EDIT:
            ui_drawContactEdit(ui_contacts.typing ? ui_state.new_channel_name
                                                  : NULL);
            break;
#endif
#ifdef CONFIG_IDENTITIES
        case MENU_IDENTITIES:
            ui_drawIdentitiesList();
            break;
        case MENU_IDENTITY_EDIT:
            ui_drawIdentityEdit(ui_ids.typing ? ui_state.new_channel_name
                                              : NULL);
            break;
#endif
#ifdef CONFIG_GPS
        // GPS menu screen
        case MENU_GPS:
            _ui_drawMenuGPS();
            break;
#endif
        // Settings menu screen
        case MENU_SETTINGS:
            _ui_drawMenuSettings(&ui_state);
            break;
        // Flash backup and restore screen
        case MENU_BACKUP_RESTORE:
            _ui_drawMenuBackupRestore(&ui_state);
            break;
        // Flash backup screen
        case MENU_BACKUP:
            _ui_drawMenuBackup(&ui_state);
            break;
        // Flash restore screen
        case MENU_RESTORE:
            _ui_drawMenuRestore(&ui_state);
            break;
        // Info menu screen
        case MENU_INFO:
            _ui_drawMenuInfo(&ui_state);
            break;
        // About menu screen
        case MENU_ABOUT:
            _ui_drawMenuAbout(&ui_state);
            break;
#ifdef CONFIG_RTC
        // Time&Date settings screen
        case SETTINGS_TIMEDATE:
            _ui_drawSettingsTimeDate();
            break;
        // Time&Date settings screen, edit mode
        case SETTINGS_TIMEDATE_SET:
            _ui_drawSettingsTimeDateSet(&ui_state);
            break;
#endif
        // Display settings screen
        case SETTINGS_DISPLAY:
            _ui_drawSettingsDisplay(&ui_state);
            break;
#ifdef CONFIG_GPS
        // GPS settings screen
        case SETTINGS_GPS:
            _ui_drawSettingsGPS(&ui_state);
            break;
#endif
#ifdef CONFIG_M17
        // M17 settings screen
        case SETTINGS_M17:
            _ui_drawSettingsM17(&ui_state);
            break;
#endif
#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
        case SETTINGS_TETRA:
            _ui_drawSettingsTetra(&ui_state);
            break;
#endif
        // FM settings screen
        case MENU_SCAN:
            _ui_drawMenuScan(&ui_state);
            break;
#ifdef UI_APPS
        case MENU_APPS:
            gfx_clearScreen();
            gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
                      color_white, "Apps");
            _ui_drawMenuList(ui_state.menu_selected, ui_appsEntryName);
            break;
#endif
        case SETTINGS_KEYS:
            _ui_drawSettingsKeys(&ui_state);
            break;
        case SETTINGS_KEY_EDIT:
            _ui_drawSettingsKeyEdit(ui_state.key_digit, key_act_pick);
            break;
        case MENU_CHAN_PLANS:
            gfx_clearScreen();
            gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
                      color_white, "Channels");
            _ui_drawMenuList(ui_state.menu_selected, _ui_planEntryName);
            break;
#ifdef CONFIG_APPS
        case APP_RUN:
            ui_drawAppRun();
            break;
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
        case APP_CODEPLUG:
            ui_drawCodeplug();
            break;
#endif
        case MENU_RANGES:
            ui_drawRangesList();
            break;
#ifdef UI_OWN_BANKS
        case MENU_BANK_EDIT:
            ui_drawBankEdit(ui_bnk.typing ? ui_state.new_channel_name : NULL);
            break;
        case MENU_BANK_CHANNELS:
            ui_drawBankChannels();
            break;
        case MENU_CE_BANKS:
            ui_drawChannelBanks();
            break;
#endif
        case MENU_RANGE_EDIT:
            if (!ui_rng.typing)
                ui_drawRangeEdit(NULL);
            else if (ui_rng.row == RGE_LABEL)
                ui_drawRangeEdit(ui_state.new_channel_name);
            else
                ui_drawRangeEdit(rng_typed);
            break;
        case SETTINGS_FM:
            _ui_drawSettingsFM(&ui_state);
            break;
        case SETTINGS_DIGITAL:
            _ui_drawSettingsDigital(&ui_state);
            break;
        case SETTINGS_DV_PAGE:
            _ui_drawSettingsDvPage(&ui_state);
            break;
        case SETTINGS_ACCESSIBILITY:
            _ui_drawSettingsAccessibility(&ui_state);
            break;
        // Screen to support resetting Settings and VFO to defaults
        case SETTINGS_RESET2DEFAULTS:
            _ui_drawSettingsReset2Defaults(&ui_state);
            break;
        // Screen to set frequency offset and step
        case SETTINGS_RADIO:
            _ui_drawSettingsRadio(&ui_state);
            break;
        // Low battery screen
#ifdef CONFIG_TETRA
        case SETTINGS_TETRA:
            _ui_drawSettingsTetra(&ui_state);
            break;
        case SETTINGS_TETRA_GROUPS:
            _ui_drawSettingsTetraGroups(&ui_state);
            break;
        case SETTINGS_TETRA_LISTS:
            _ui_drawSettingsTetraLists(&ui_state);
            break;
        case SETTINGS_TETRA_LIST_EDIT:
            _ui_drawSettingsTetraListEdit(&ui_state);
            break;
        case SETTINGS_TETRA_LIST_DELETE:
            _ui_drawSettingsTetraListDelete(&ui_state);
            break;
#endif
#ifdef CONFIG_P25_RX
        case SETTINGS_P25:
            _ui_drawSettingsP25(&ui_state);
            break;
#endif
#ifdef CONFIG_DMR
        case SETTINGS_DMR:
            _ui_drawSettingsDmr(&ui_state);
            break;
        case SETTINGS_DMR_CONTACTS:
            _ui_drawSettingsDmrContacts(&ui_state);
            break;
        case SETTINGS_DMR_CONTACT_EDIT:
            _ui_drawSettingsDmrContactEdit(&ui_state);
            break;
        case SETTINGS_DMR_LISTS:
            _ui_drawSettingsDmrLists(&ui_state);
            break;
        case SETTINGS_DMR_LIST_EDIT:
            _ui_drawSettingsDmrListEdit(&ui_state);
            break;
#endif
        case MENU_CHANNEL_SAVE:
            _ui_drawChannelSave(&ui_state);
            break;
        case MENU_CHANNEL_DELETE:
            _ui_drawChannelDelete(&ui_state);
            break;
        case MENU_CHANNEL_EDIT:
            _ui_drawChannelEdit(&ui_state);
            break;
        case LOW_BAT:
            _ui_drawLowBatteryScreen();
            break;
        case MAIN_SPECTRUM:
            _ui_drawSpectrum(&ui_state);
            break;
        case MAIN_CLOSE_CALL:
            _ui_drawCloseCall();
            break;
#ifdef CONFIG_MESSAGES
        // Messages inbox list view
        case MESSAGES_LIST:
            _ui_drawMessagesList(&ui_state);
            break;
        // Messages detail view
        case MESSAGES_DETAIL:
            _ui_drawMessagesDetail(&ui_state);
            break;
        // Messages compose screen
        case MESSAGES_COMPOSE:
            _ui_drawMessagesCompose(&ui_state);
            break;
#endif
    }

    /* Divider under the slim title bar, as under the compact header. */
    if (slim)
        gfx_drawHLine(layout.top_h, 1, ui_theme()->divider);

    /* Channel number being typed. */
    if (_ui_numShown())
        _ui_drawNumEntry();
    else if (!macro_menu && _ui_isMainScreen(state.ui_screen) &&
             getTick() < range_bubble_end)
        _ui_drawBubble(range_bubble);

    // If MACRO menu is active draw it, the value just set over it
    if(macro_menu)
    {
        _ui_drawDarkOverlay();
        _ui_drawMacroMenu(&ui_state);
        if (getTick() < range_bubble_end)
            _ui_drawBubble(range_bubble);
    }

    /* A number refused while typing (out of bounds), on any screen */
    if (getTick() < num_bubble_end)
        _ui_drawBubble(num_bubble);

#if defined(CONFIG_DMR_RX)
    /* A PTT that woke no repeater (DMR): told, as the tone does */
    bool no_rpt = false;
    {
        long long t = dmrStatus_noRepeaterTick();

        if (t != 0 && getTick() - t < 2500) {
            _ui_drawBubble("No repeater");
            no_rpt = true;
        }
    }
#endif

    if (ui_state.tx_prohibit_until != 0 &&
        getTick() < ui_state.tx_prohibit_until)
    {
        point_t box = { 8, (int16_t)(CONFIG_SCREEN_HEIGHT / 2 - 14) };
        uint16_t bw = (uint16_t)(CONFIG_SCREEN_WIDTH - 16);
        uint16_t bh = 28;
        color_t fill = { 20, 20, 20, 255 };

        gfx_drawRect(box, bw, bh, fill, true);
        gfx_drawRect(box, bw, bh, color_white, false);
        gfx_print((point_t){ 0, (int16_t)(box.y + 18) }, layout.menu_font,
                  TEXT_ALIGN_CENTER, color_white, "%s",
                  currentLanguage->txProhibited);
    }

    redraw_needed = false;
    if (last_state.ui_screen == MAIN_SPECTRUM ||
        last_state.ui_screen == MAIN_CLOSE_CALL)
        redraw_needed = true;
    if (ui_state.tx_prohibit_until != 0)
        redraw_needed = true;
#if defined(CONFIG_DMR_RX)
    if (no_rpt)
        redraw_needed = true;
#endif
    return true;
}

bool ui_pushEvent(const uint8_t type, const uint32_t data)
{
    uint8_t newHead = (evQueue_wrPos + 1) % MAX_NUM_EVENTS;

    // Queue is full
    if(newHead == evQueue_rdPos) return false;

    // Preserve atomicity when writing the new element into the queue.
    event_t event;
    event.type    = type;
    event.payload = data;

    evQueue[evQueue_wrPos] = event;
    evQueue_wrPos = newHead;

    return true;
}

void ui_terminate()
{
}
