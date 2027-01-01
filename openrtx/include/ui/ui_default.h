/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_DEFAULT_H
#define UI_DEFAULT_H

#include <stdbool.h>
#include "core/state.h"
#include "core/graphics.h"
#include "interfaces/keyboard.h"
#include <stdint.h>
#include "core/event.h"
#include "hwconfig.h"
#include "core/ui.h"
#include "core/messages.h"

// Maximum menu entry length
#define MAX_ENTRY_LEN 21
// Frequency digits
#define FREQ_DIGITS 7
// Time & Date digits
#define TIMEDATE_DIGITS 10
// Max number of UI events
#define MAX_NUM_EVENTS 16

/* Menu > Apps, when the build has an app (ui/ui_apps.h). */
#if defined(CONFIG_APPS) || defined(CONFIG_C62_CODEPLUG_LINK)
#define UI_APPS
#endif

enum uiScreen
{
    MAIN_VFO = 0,
    MAIN_VFO_INPUT,
    MAIN_MEM,
    MODE_VFO,
    MODE_MEM,
    MENU_TOP,
    MENU_BANK,
    MENU_CHANNEL,
    MENU_CONTACTS,
    MENU_GPS,
    MENU_SETTINGS,
    MENU_BACKUP_RESTORE,
    MENU_BACKUP,
    MENU_RESTORE,
    MENU_INFO,
    MENU_ABOUT,
    SETTINGS_TIMEDATE,
    SETTINGS_TIMEDATE_SET,
    SETTINGS_DISPLAY,
    SETTINGS_GPS,
    SETTINGS_RADIO,
    SETTINGS_M17,
    SETTINGS_FM,
    SETTINGS_DIGITAL,
    SETTINGS_DV_PAGE,
#if defined(CONFIG_TETRA) || defined(CONFIG_TETRA_AFC)
    SETTINGS_TETRA,
#endif
#ifdef CONFIG_TETRA
    SETTINGS_TETRA_GROUPS,
    SETTINGS_TETRA_LISTS,
    SETTINGS_TETRA_LIST_EDIT,
#endif
    SETTINGS_ACCESSIBILITY,
    SETTINGS_RESET2DEFAULTS,
    MENU_CHANNEL_SAVE,
    MENU_CHANNEL_DELETE,
    MENU_CHANNEL_EDIT,
#ifdef CONFIG_TETRA
    SETTINGS_TETRA_LIST_DELETE,
#endif
#ifdef CONFIG_DMR
    SETTINGS_DMR,
    SETTINGS_DMR_CONTACTS,
    SETTINGS_DMR_CONTACT_EDIT,
    SETTINGS_DMR_LISTS,
    SETTINGS_DMR_LIST_EDIT,
#endif
#ifdef CONFIG_P25_RX
    SETTINGS_P25,
#endif
    LOW_BAT,
    MAIN_SPECTRUM,
    MAIN_CLOSE_CALL,
#ifdef CONFIG_CONTACTS_DB
    MENU_CONTACT_CARD,
    MENU_CONTACT_EDIT,
#endif
#ifdef CONFIG_IDENTITIES
    MENU_IDENTITIES,
    MENU_IDENTITY_EDIT,
#endif
    MENU_SCAN,
    MENU_RANGES,
    MENU_RANGE_EDIT,
    MENU_BANK_EDIT,
    MENU_BANK_CHANNELS,
    MENU_CE_BANKS,
#ifdef UI_APPS
    MENU_APPS,
#endif
#ifdef CONFIG_APPS
    APP_RUN,          /* A loadable app's own screen (core/app_host.h) */
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
    APP_CODEPLUG,
#endif
    SETTINGS_KEYS,    /* Long press of the digits, list of the keys */
    SETTINGS_KEY_EDIT, /* ... and the action of one key */
    MENU_CHAN_PLANS,  /* Quick menu, long 5: the VFO's channel plan */
    MESSAGES_LIST,
    MESSAGES_DETAIL,
    MESSAGES_COMPOSE,
};

/* Banks made on the radio (core/scan_banks.h), and Skip scan. */
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
#define UI_OWN_BANKS
#endif

/**
 * Fields of the memory-channel editor (order depends on mode).
 */
enum channelEditItems
{
    CE_LABEL = 0,
    CE_RX_FREQ,
    CE_TX_FREQ,
    CE_MODE,
    CE_FM_RX_TYPE,
    CE_FM_RX_TONE,
    CE_FM_TX_TYPE,
    CE_FM_TX_TONE,
    CE_FM_BW,
    CE_M17_CAN,
    CE_M17_DEST,
    CE_TETRA_LIST,
    CE_TETRA_GSSI,
    CE_ROAM,
    CE_NXDN_RAN,
    CE_NXDN_SRC,
    CE_NXDN_DST,
    CE_DSTAR_UR,
    CE_DSTAR_RPT1,
    CE_DSTAR_RPT2,
    CE_YSF_RX,
    CE_YSF_TX,
    CE_YSF_DEST,
    CE_YSF_DEV,
    CE_YSF_DT,
    CE_DPMR_OWN,
    CE_DPMR_CALLED,
    CE_DMR_CC,
    CE_DMR_CALL,
    CE_DMR_TS,
    CE_NXDN_BW,
    CE_DMR_TG,
    CE_DMR_LIST,
    CE_P25_NAC,
    CE_IDENTITY,
    CE_POWER,
    CE_BANKS,
    CE_SKIP,
    CE_SAVE,
    CE_NUM
};

enum SetRxTx
{
    SET_RX = 0,
    SET_TX
};

// This enum is needed to have item numbers that match
// menu elements even if some elements may be missing (GPS)
enum menuItems
{
    M_BANK = 0,
    M_CHANNEL,
    M_CONTACTS,
#ifdef CONFIG_GPS
    M_GPS,
#endif
#ifdef CONFIG_MESSAGES
    M_MESSAGES,
#endif
    M_SETTINGS,
    M_SPECTRUM,
    M_CLOSE_CALL,
    M_SCAN,
#ifdef UI_APPS
    M_APPS,
#endif
    M_INFO,             /* Info and About stay last */
    M_ABOUT
};

enum settingsItems
{
    S_DISPLAY = 0,
#ifdef CONFIG_RTC
    S_TIMEDATE,
#endif
#ifdef CONFIG_GPS
    S_GPS,
#endif
    S_RADIO,
    S_FM,
    S_DIGITAL,
    S_ACCESSIBILITY,
    S_KEYS,
    S_RESET2DEFAULTS,
};

#if defined(CONFIG_TETRA) || defined(CONFIG_TETRA_AFC)
enum settingsTetraItems
{
#ifdef CONFIG_TETRA
    T_LISTEN_ALL = 0,
    T_LIST,
    T_GROUPS,
    T_LISTS,
    T_ISSI,
    T_GSSI,
#ifdef CONFIG_TETRA_AFC
    T_AFC,
#endif
#else
    T_AFC = 0,
#endif
    T_NUM
};

/*
 * Settings > Digital > DMR: Moni CC, Moni TG, Moni TS (both slots
 * heard), then the colour code, timeslot and talkgroup of the channel
 * in use (a VFO's too), then the contacts and the RX lists. The DMR ID
 * is the identity's.
 */
#define DMR_S_MONI_CC  0
#define DMR_S_MONI_TG  1
#define DMR_S_MONI_TS  2
#define DMR_S_CC       3
#define DMR_S_TS       4
#define DMR_S_TG       5
#define DMR_S_RX_LIST  6
#define DMR_S_CONTACTS 7
#define DMR_S_LISTS    8
#define DMR_S_RPT_TIME 9   /* repeater TX timing, 0 to 55 ms */
#define DMR_S_TS_GATE  10  /* PA off in the other slot, repeater */
#define DMR_S_HOLD     11  /* reply hold: the call heard kept, answered */
#define DMR_S_OTHER_TS 12  /* the other timeslot's call shown smaller */
#define DMR_S_NUM      13

/*
 * Settings > Digital > P25: follow, encrypted calls, talkgroups, then
 * the NAC and talkgroup of the channel in use (a VFO's too)
 */
#define P25_S_NAC 3
#define P25_S_TG  4
#define P25_S_NUM 5

enum settingsTetraListsItems
{
    /* menu_selected indexes the list slot 0..TETRA_LIST_MAX-1 */
    TL_COUNT = TETRA_LIST_MAX
};
#endif

enum backupRestoreItems
{
    BR_BACKUP = 0,
    BR_RESTORE
};

enum displayItems
{
#ifdef CONFIG_SCREEN_BRIGHTNESS
    D_BRIGHTNESS = 0,
#endif
#ifdef CONFIG_SCREEN_CONTRAST
    D_CONTRAST,
#endif
    D_TIMER,
    D_KBD,
    D_BATTERY,
    D_CH_DISPLAY,
    D_HEADER
};

#ifdef CONFIG_GPS
enum settingsGPSItems
{
    G_ENABLED = 0,
#ifdef CONFIG_RTC
    G_SET_TIME,
    G_TIMEZONE
#endif
};
#endif

enum settingsAccessibilityItems
{
    A_MACRO_LATCH = 0,
    A_LEVEL,
    A_PHONETIC,
};

enum settingsRadioItems
{
    R_OFFSET,
    R_DIRECTION,
    R_STEP,
    R_DUAL_WATCH,
    R_DW_HOLD,
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    R_EXTENDED_RX,
    R_TONE_BURST,
#endif
    R_SPECTRUM_BINS,
    R_SPECTRUM_JUMP,
    R_SPECTRUM_VIEW,
    R_TX_CORR,
    R_MIC_GAIN,
    R_MIC_GAIN_DIG,
    R_MIC_NOISE,
    R_REVERSE,
    R_MONO,
};

enum dvMenuKind
{
    DV_KIND_CALL = 0,
    DV_KIND_M17,
    DV_KIND_DSTAR,
    DV_KIND_NXDN,
    DV_KIND_DPMR,
    DV_KIND_YSF,
    DV_KIND_TETRA,
    DV_KIND_DMR,
    DV_KIND_P25
};

enum settingsM17Items
{
    M17_METATEXT = 0,
    M17_CAN,
    M17_CAN_RX
};

enum settingsFMItems
{
    FM_RxToneType = 0,
    FM_RxToneCode,
    FM_TxToneType,
    FM_TxToneCode,
    FM_Bandwidth
};

/** Menu > Scan. */
enum scanMenuItems
{
    SC_START = 0,
    SC_STOP_ON,
    SC_RESUME,
    SC_RANGE,
    SC_RANGES,
    SC_COUNT
};

/**
 * Struct containing a set of positions and sizes that get
 * calculated for the selected display size.
 * Using these parameters make the UI automatically adapt
 * To displays of different sizes
 */
typedef struct layout_t
{
    uint16_t hline_h;
    uint16_t top_h;
    uint16_t line1_h;
    uint16_t line2_h;
    uint16_t line3_h;
    uint16_t line3_large_h;
    uint16_t line4_h;
    uint16_t menu_h;
    uint16_t bottom_h;
    uint16_t bottom_pad;
    uint16_t status_v_pad;
    uint16_t horizontal_pad;
    uint16_t text_v_offset;
    point_t top_pos;
    point_t line1_pos;
    point_t line2_pos;
    point_t line3_pos;
    point_t line3_large_pos;
    point_t line4_pos;
    point_t bottom_pos;
    fontSize_t top_font;
    symbolSize_t top_symbol_size;
    fontSize_t line1_font;
    symbolSize_t line1_symbol_size;
    fontSize_t line2_font;
    symbolSize_t line2_symbol_size;
    fontSize_t line3_font;
    symbolSize_t line3_symbol_size;
    fontSize_t line3_large_font;
    fontSize_t line4_font;
    symbolSize_t line4_symbol_size;
    fontSize_t bottom_font;
    fontSize_t input_font;
    fontSize_t menu_font;
    fontSize_t message_font;
} layout_t;

/**
 * This structs contains state variables internal to the
 * UI that need to be kept between executions of the UI
 * This state does not need to be saved on device poweroff
 */
typedef struct ui_state_t
{
    // Index of the currently selected menu entry
    uint16_t menu_selected;
    // If true we can change a menu entry value with UP/DOWN
    bool edit_mode;
    bool input_locked;
    // Variables used for VFO input
    uint8_t input_number;
    uint16_t input_position;
    uint8_t input_set;
    long long last_keypress;
    freq_t new_rx_frequency;
    freq_t new_tx_frequency;
    char new_rx_freq_buf[16];
    char new_tx_freq_buf[16];
    size_t m17_meta_text_scroll_position;
    long long m17_meta_text_last_scroll_tick;
    char new_meta_text[53];
    bool edit_meta_text;
#ifdef CONFIG_RTC
    // Variables used for Time & Date input
    datetime_t new_timedate;
    char new_date_buf[9];
    char new_time_buf[9];
#endif
    char new_callsign[10];
    uint8_t key_digit;      /* Key Shortcuts: the key being set */
    char new_channel_name[CPS_STR_SIZE];
    char new_list_name[TETRA_LIST_NAME_SIZE];
    uint16_t save_channel_index;
    uint8_t  edit_list_index;   /* 0-based list being edited */
    bool     group_label_edit;  /* TETRA group label being typed */
    channel_t edit_channel;     /* Working copy in MENU_CHANNEL_EDIT */
    bool     creating_channel;  /* true: free slot ← VFO, then label */
    freq_t new_offset;
    // Which state to return to when we exit menu
    uint8_t last_main_state;
    uint8_t dv_page; /* which digital mode the settings page edits */
    /* Show "TX prohibited" until this tick (0 = hidden) */
    long long tx_prohibit_until;
    /* Spectrum: vertical range in dB (80 = full scale) */
    uint8_t spec_range_db;
    /* Spectrum of the memory channels: list size, centre, its name */
    bool spec_mem;
    uint16_t spec_mem_count;
    uint16_t spec_mem_pos;
    char spec_mem_name[CPS_STR_SIZE];
    bool spec_sql_edit;                /* * : squelch bar being set */
#if defined(CONFIG_UI_NO_KEYBOARD)
    uint8_t macro_menu_selected;
#endif // UI_NO_KEYBOARD
    // Sequence number of the message currently highlighted in
    // MESSAGES_LIST, pinned the same way as messages_detail_seq below: a
    // keypress can be processed many UI-loop ticks after the frame the
    // user saw, and a new message arriving in between shifts every later
    // entry's index (newest-first sort), which would otherwise make
    // ENTER act on the wrong row. 0 means "not yet pinned" (screen just
    // entered); UINT32_MAX means the virtual "New Message" row.
    uint32_t messages_list_seq;
    // Sequence number of the message pinned in MESSAGES_DETAIL. Using the
    // sequence (rather than a snapshot index) means the detail view keeps
    // showing the same message across a snapshot rebuild even if its
    // position shifts; see messages_findBySequence().
    uint32_t messages_detail_seq;
    // Body scroll offset (pixels) and its current maximum in MESSAGES_DETAIL.
    int16_t detail_scroll;
    int16_t detail_scroll_max;
    char compose_recipient[MSG_ADDR_MAX_LEN];
    // Compose draft, MSG_BODY_MAX_LEN bytes on the heap rather than paid
    // for statically: allocated when the compose screen is entered and
    // freed when it is left, so it is non-NULL exactly while ui_screen ==
    // MESSAGES_COMPOSE.
    char *compose_body;
    uint8_t compose_focus;
    bool compose_editing;
    bool compose_body_editing;
    bool compose_is_reply;
}
ui_state_t;

extern layout_t layout;
extern state_t last_state;
extern bool    macro_latched;
extern const char *menu_items[];
extern const char *settings_items[];
extern const char *display_items[];
extern const char *settings_gps_items[];
extern const char *settings_radio_items[];
extern const char *settings_m17_items[];
extern const char *settings_fm_items[];
#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
extern const char *settings_tetra_items[];
extern const uint8_t settings_tetra_num;
#endif
extern const char * settings_accessibility_items[];
extern const char *backup_restore_items[];
extern const char *info_items[];
extern const char *authors[];
extern const uint8_t menu_num;
extern const uint8_t settings_num;
extern const uint8_t display_num;
extern const uint8_t settings_gps_num;
extern const uint8_t settings_radio_num;
extern const uint8_t settings_m17_num;
extern const uint8_t settings_fm_num;
extern const uint8_t settings_accessibility_num;
extern const uint8_t backup_restore_num;
extern const uint8_t info_num;
extern const uint8_t author_num;
extern const color_t color_black;
extern const color_t color_grey;
extern const color_t color_white;
extern const color_t yellow_fab413;
extern const color_t color_blue;
extern const color_t color_orange;
extern const color_t color_green;
extern const color_t color_red;
extern const color_t color_dim;

/**
 * \brief Whether the squelch level applies to an operating mode.
 *
 * @param mode: operating mode of a channel.
 * @return true for FM, AM, USB, LSB and Auto; false for the digital modes.
 */
bool ui_modeHasSquelch(uint8_t mode);

/**
 * \brief Label of a VFO tuned to a channel of its channel plan.
 *
 * @param ch: the VFO.
 * @param buf: the label ("Marine 16"), when it is in a plan.
 * @param len: size of buf.
 * @return true when the VFO is on a channel of its plan.
 */
bool ui_planLabel(const channel_t *ch, char *buf, size_t len);

/**
 * \brief Cut a text at its end until it fits a width, so that gfx_print
 * does not wrap it onto the line below.
 *
 * @param buf: the text, shortened in place.
 * @param fs: font it is printed with.
 * @param w: room in pixels.
 */
void ui_fitText(char *buf, fontSize_t fs, uint16_t w);

#endif /* UI_DEFAULT_H */
