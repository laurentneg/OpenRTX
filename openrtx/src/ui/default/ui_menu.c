/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>
#include "ui/ui_banks.h"
#include "core/mem_list.h"
#include "core/utils.h"
#include "ui/ui_default.h"
#include "core/dual_watch.h"
#include "core/chan_dst.h"
#include "core/freq_dir.h"
#include "core/fm_tone.h"
#include "core/key_actions.h"
#include "core/roam_chan.h"
#include "ui/ui_theme.h"
#include "interfaces/nvmem.h"
#include "interfaces/cps_io.h"
#include "interfaces/platform.h"
#include "interfaces/delays.h"
#include "core/memory_profiling.h"
#include "ui/ui_strings.h"
#include "core/voicePromptUtils.h"
#include "core/spectrum.h"
#include "core/mic_gain.h"
#include "hwconfig.h"
#include "core/identity.h"
#include "protocols/YSF/ysf.h"

#ifdef PLATFORM_TTWRPLUS
#include "drivers/baseband/SA8x8.h"
#endif

/* UI main screen helper functions, their implementation is in "ui_main.c" */
extern void _ui_drawMainBottom();
extern const char* _ui_getToneEnabledString(bool tone_tx_enable,
                            bool tone_rx_enable, bool use_abbreviation);

static char priorSelectedMenuName[MAX_ENTRY_LEN] = "\0";
static char priorSelectedMenuValue[MAX_ENTRY_LEN] = "\0";
static bool priorEditMode = false;
static uint32_t lastValueUpdate=0;

const char *display_timer_values[] =
{
    "OFF",
    "5 s",
    "10 s",
    "15 s",
    "20 s",
    "25 s",
    "30 s",
    "1 min",
    "2 min",
    "3 min",
    "4 min",
    "5 min",
    "15 min",
    "30 min",
    "45 min",
    "1 hour"
};
void _ui_reset_menu_anouncement_tracking()
 {
     *priorSelectedMenuName='\0';
     *priorSelectedMenuValue='\0';
 }

static bool DidSelectedMenuItemChange(char* menuName, char* menuValue)
{
    // menu name can't be empty.
    if ((menuName == NULL) || (*menuName == '\0'))
        return false;

    // If value is supplied it can't be empty but it does not have to be supplied.
    if ((menuValue != NULL) && (*menuValue == '\0'))
        return false;

    if (strcmp(menuName, priorSelectedMenuName) != 0)
    {
        strcpy(priorSelectedMenuName, menuName);
        if (menuValue != NULL)
            strcpy(priorSelectedMenuValue, menuValue);
        else
            *priorSelectedMenuValue = '\0'; // reset it since we've changed menu item.

        return true;
    }

    if ((menuValue != NULL) && (strcmp(menuValue, priorSelectedMenuValue) != 0))
    {
        // avoid chatter when value changes rapidly!
    uint32_t now=getTick();

        uint32_t interval=now - lastValueUpdate;
        lastValueUpdate = now;
        if (interval < 1000)
            return false;
        strcpy(priorSelectedMenuValue, menuValue);
        return true;
    }

    return false;
}
/*
Normally we determine if we should say the word menu if a menu entry has no
associated value that can be changed.
There are some menus however with no associated value which are not submenus,
e.g. the entries under Channels, contacts, Info,
which are navigable but not modifyable.
*/
static bool ScreenContainsReadOnlyEntries(int menuScreen)
{
    switch (menuScreen)
    {
    case MENU_CHANNEL:
    case MENU_CONTACTS:
    case MENU_INFO:
        return true;
    }
    return false;
}

static void announceMenuItemIfNeeded(char* name, char* value, bool editMode)
{
    if (state.settings.vpLevel < vpLow)
        return;

    if ((name == NULL) || (*name == '\0'))
        return;

    if (DidSelectedMenuItemChange(name, value) == false)
        return;

    // Stop any prompt in progress and/or clear the buffer.
    vp_flush();

    vp_announceText(name, vpqDefault);
// We determine if we should say the word Menu as follows:
// The name has no  associated value ,
// i.e. does not represent a modifyable name/value pair.
// We're not in edit mode.
// The screen is navigable but entries  are readonly.
    if (!value && !editMode && !ScreenContainsReadOnlyEntries(state.ui_screen))
        vp_queueStringTableEntry(&currentLanguage->menu);

    if (editMode)
        vp_queuePrompt(PROMPT_EDIT);
    if ((value != NULL) && (*value != '\0'))
        vp_announceText(value, vpqDefault);

    vp_play();
}

/* Whether a text takes one line from w pixels before the right edge. */
static bool _ui_textFits(const char *buf, fontSize_t fs, uint16_t w)
{
    /* gfx_getTextWidth stops counting at the screen width: measure lines. */
    uint16_t x0 = (w < CONFIG_SCREEN_WIDTH)
                ? (uint16_t)(CONFIG_SCREEN_WIDTH - w) : 0;

    return gfx_measureText(fs, buf, x0, CONFIG_SCREEN_WIDTH, SIZE_MAX)
           <= gfx_measureText(fs, "", x0, CONFIG_SCREEN_WIDTH, SIZE_MAX);
}

void ui_fitText(char *buf, fontSize_t fs, uint16_t w)
{
    size_t n = strlen(buf);

    if (_ui_textFits(buf, fs, w))
        return;
    while (n > 0 && !_ui_textFits(buf, fs, w))
        buf[--n] = '\0';
    // No dangling blank at the cut
    while (n > 0 && buf[n - 1] == ' ')
        buf[--n] = '\0';
}

void _ui_drawMenuList(uint16_t selected, int (*getCurrentEntry)(char *buf, uint8_t max_len, uint16_t index))
{
    point_t pos = layout.line1_pos;
    // Number of menu entries that fit in the screen height
    uint16_t entries_in_screen = (CONFIG_SCREEN_HEIGHT - 1 - pos.y) / layout.menu_h + 1;
    uint16_t scroll = 0;
    char entry_buf[MAX_ENTRY_LEN] = "";
    color_t text_color = color_white;
    for(int item=0, result=0; (result == 0) && (pos.y < CONFIG_SCREEN_HEIGHT); item++)
    {
        // If selection is off the screen, scroll screen
        if(selected >= entries_in_screen)
            scroll = selected - entries_in_screen + 1;
        // Call function pointer to get current menu entry string
        result = (*getCurrentEntry)(entry_buf, sizeof(entry_buf), item+scroll);
        if(result != -1)
        {
            text_color = color_white;
            if(item + scroll == selected)
            {
                // Selected row, compensating for text height
                text_color = ui_drawSelection(pos.y - layout.menu_h + 3,
                                              layout.menu_h, false);
                announceMenuItemIfNeeded(entry_buf, NULL, false);
            }
            // A long channel label would wrap over the next row
            ui_fitText(entry_buf, layout.menu_font,
                       (uint16_t)(CONFIG_SCREEN_WIDTH - 1 - pos.x));
            gfx_print(pos, layout.menu_font, TEXT_ALIGN_LEFT, text_color, "%s",
                      entry_buf);
            pos.y += layout.menu_h;
        }
    }
}

void _ui_drawMenuListValue(ui_state_t* ui_state, uint16_t selected,
                           int (*getCurrentEntry)(char *buf, uint8_t max_len, uint16_t index),
                           int (*getCurrentValue)(char *buf, uint8_t max_len, uint16_t index))
{
    point_t pos = layout.line1_pos;
    // Number of menu entries that fit in the screen height
    uint16_t entries_in_screen = (CONFIG_SCREEN_HEIGHT - 1 - pos.y) / layout.menu_h + 1;
    uint16_t scroll = 0;
    char entry_buf[MAX_ENTRY_LEN] = "";
    char value_buf[MAX_ENTRY_LEN] = "";
    color_t text_color = color_white;
    for(int item=0, result=0; (result == 0) && (pos.y < CONFIG_SCREEN_HEIGHT); item++)
    {
        // If selection is off the screen, scroll screen
        if(selected >= entries_in_screen)
            scroll = selected - entries_in_screen + 1;
        // Call function pointer to get current menu entry string
        result = (*getCurrentEntry)(entry_buf, sizeof(entry_buf), item+scroll);
        // Call function pointer to get current entry value string
        result = (*getCurrentValue)(value_buf, sizeof(value_buf), item+scroll);
        if(result != -1)
        {
            text_color = color_white;
            if(item + scroll == selected)
            {
                // Draw rectangle under selected item, compensating for text height
                // If we are in edit mode, draw a hollow rectangle
                text_color = ui_drawSelection(pos.y - layout.menu_h + 3,
                                              layout.menu_h,
                                              ui_state->edit_mode);
                bool editModeChanged = priorEditMode != ui_state->edit_mode;
                priorEditMode = ui_state->edit_mode;
                // force the menu item to be spoken  when the edit mode changes.
                // E.g. when pressing Enter on Display Brightness etc.
                if (editModeChanged)
                    priorSelectedMenuName[0]='\0';
                if (!ui_state->edit_mode || editModeChanged)
                {// If in edit mode, only want to speak the char being entered,,
            //not repeat the entire display.
                    announceMenuItemIfNeeded(entry_buf, value_buf,
                                             ui_state->edit_mode);
                }
            }
            // The value gets the room the name leaves, nothing overlaps
            {
                uint16_t room = (uint16_t)(CONFIG_SCREEN_WIDTH - 1 - pos.x);
                uint16_t ew;

                ui_fitText(entry_buf, layout.menu_font, room);
                ew = (uint16_t)(gfx_getTextWidth(layout.menu_font, entry_buf)
                                + 6);
                room = (room > ew) ? (uint16_t)(room - ew) : 0;
                // Typing: keep the end, where the next letter goes
                if ((item + scroll == selected) && ui_state->edit_mode)
                {
                    size_t n = strlen(value_buf);

                    // Drop letters at the front until the rest fits
                    while (n > 1 &&
                           !_ui_textFits(value_buf, layout.menu_font, room))
                        memmove(value_buf, value_buf + 1, n--);
                }
                else
                    ui_fitText(value_buf, layout.menu_font, room);
            }
            gfx_print(pos, layout.menu_font, TEXT_ALIGN_LEFT, text_color, "%s",
                      entry_buf);
            gfx_print(pos, layout.menu_font, TEXT_ALIGN_RIGHT, text_color, "%s",
                      value_buf);
            pos.y += layout.menu_h;
        }
    }
}

int _ui_getMenuTopEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= menu_num) return -1;
    if(index == M_SCAN)
        sniprintf(buf, max_len, "%s", currentLanguage->scan);
    else
        sniprintf(buf, max_len, "%s", menu_items[index]);
    return 0;
}

static int _ui_getScanEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    switch (index)
    {
        case SC_START:
            sniprintf(buf, max_len, "%s", currentLanguage->scanStart);
            break;
        case SC_STOP_ON:
            sniprintf(buf, max_len, "%s", currentLanguage->scanStopOn);
            break;
        case SC_RESUME:
            sniprintf(buf, max_len, "%s", currentLanguage->scanResume);
            break;
        case SC_RANGE:
            sniprintf(buf, max_len, "%s", currentLanguage->scanDefRange);
            break;
        case SC_RANGES:
            sniprintf(buf, max_len, "%s", currentLanguage->scanRanges);
            break;
        default:
            return -1;
    }
    return 0;
}

static int _ui_getScanValueName(char *buf, uint8_t max_len, uint16_t index)
{
    const settings_t *s = &last_state.settings;

    switch (index)
    {
        case SC_START:
            buf[0] = '\0';
            break;
        case SC_STOP_ON:
            sniprintf(buf, max_len, "%s",
                      s->scan_carrier ? currentLanguage->scanCarrier
                                      : currentLanguage->scanValid);
            break;
        case SC_RESUME:
            if (s->scan_resume == SCAN_RESUME_2S)
                sniprintf(buf, max_len, "2 s");
            else if (s->scan_resume == SCAN_RESUME_NEVER)
                sniprintf(buf, max_len, "%s", currentLanguage->scanNever);
            else
                sniprintf(buf, max_len, "5 s");
            break;
        case SC_RANGE:
        {
            const scanRangeTable_t *t = &last_state.scan_ranges;

            if (t->def == 0 || t->def > SCAN_RANGE_MAX ||
                !scan_range_ok(&t->r[t->def - 1]))
                sniprintf(buf, max_len, "%s", currentLanguage->scanNone);
            else
                scan_range_label(&t->r[t->def - 1], buf, max_len);
            break;
        }
        case SC_RANGES:
            sniprintf(buf, max_len, "%u", scan_ranges_count(
                                              &last_state.scan_ranges));
            break;
        default:
            return -1;
    }
    return 0;
}

void _ui_drawMenuScan(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER, color_white,
              currentLanguage->scan);
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getScanEntryName, _ui_getScanValueName);
}

int _ui_getSettingsEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_num) return -1;
    sniprintf(buf, max_len, "%s", settings_items[index]);
    return 0;
}

int _ui_getDisplayEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= display_num) return -1;
    if(index == D_KBD)
        sniprintf(buf, max_len, "%s", currentLanguage->keypad);
    else if(index == D_HEADER)
        sniprintf(buf, max_len, "%s", currentLanguage->header);
    else
        sniprintf(buf, max_len, "%s", display_items[index]);
    return 0;
}

int _ui_getDisplayValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= display_num) return -1;
    uint8_t value = 0;
    switch(index)
    {
#ifdef CONFIG_SCREEN_BRIGHTNESS
        case D_BRIGHTNESS:
            value = last_state.settings.brightness;
            break;
#endif
#ifdef CONFIG_SCREEN_CONTRAST
        case D_CONTRAST:
            value = last_state.settings.contrast;
            break;
#endif
        case D_TIMER:
            sniprintf(buf, max_len, "%s",
                     display_timer_values[last_state.settings.display_timer]);
            return 0;
        case D_KBD:
            sniprintf(buf, max_len, "%s",
                     display_timer_values[last_state.settings.kbd_timer]);
            return 0;
        case D_BATTERY:
            sniprintf(buf, max_len, "%s",
                     (last_state.settings.showBatteryIcon) ?
                     currentLanguage->on :
                     currentLanguage->off);
	    return 0;
        case D_CH_DISPLAY:
            switch (last_state.settings.ch_display)
            {
                case CH_DISPLAY_FREQ:
                    sniprintf(buf, max_len, "%s", currentLanguage->freqOnly);
                    break;
                case CH_DISPLAY_LABEL:
                    sniprintf(buf, max_len, "%s", currentLanguage->labelOnly);
                    break;
                case CH_DISPLAY_NUM:
                    sniprintf(buf, max_len, "%s", currentLanguage->numOnly);
                    break;
                case CH_DISPLAY_LABEL_NUM:
                    sniprintf(buf, max_len, "%s",
                              currentLanguage->labelAndNum);
                    break;
                case CH_DISPLAY_LABEL_FREQ_NUM:
                    sniprintf(buf, max_len, "%s",
                              currentLanguage->labelFreqAndNum);
                    break;
                default:
                    sniprintf(buf, max_len, "%s",
                              currentLanguage->labelAndFreq);
                    break;
            }
            return 0;
        case D_HEADER:
            sniprintf(buf, max_len, "%s",
                      ui_headerCompactWanted()
                          ? currentLanguage->headerCompact
                          : currentLanguage->headerFull);
            return 0;
    }
    sniprintf(buf, max_len, "%d", value);
    return 0;
}

#ifdef CONFIG_GPS
int _ui_getSettingsGPSEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_gps_num) return -1;
    sniprintf(buf, max_len, "%s", settings_gps_items[index]);
    return 0;
}

int _ui_getSettingsGPSValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_gps_num) return -1;
    switch(index)
    {
        case G_ENABLED:
            sniprintf(buf, max_len, "%s", (last_state.settings.gps_enabled) ?
                                                      currentLanguage->on  :
                                                      currentLanguage->off);
            break;
#ifdef CONFIG_RTC
        case G_SET_TIME:
            sniprintf(buf, max_len, "%s", (last_state.settings.gpsSetTime) ?
                                               currentLanguage->on :
                                               currentLanguage->off);
            break;
        case G_TIMEZONE:
        {
            int8_t tz_hr = (last_state.settings.utc_timezone / 2);
            int8_t tz_mn = (last_state.settings.utc_timezone % 2) * 5;
            char   sign  = ' ';

            if(last_state.settings.utc_timezone > 0)
            {
                sign = '+';
            }
            else if(last_state.settings.utc_timezone < 0)
            {
                sign   = '-';
                tz_hr *= (-1);
                tz_mn *= (-1);
            }

            sniprintf(buf, max_len, "%c%d.%d", sign, tz_hr, tz_mn);
        }
            break;
#endif
    }
    return 0;
}
#endif

int _ui_getRadioEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_radio_num) return -1;
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    if (index == R_EXTENDED_RX) {
        sniprintf(buf, max_len, "%s", currentLanguage->extendedRx);
        return 0;
    }
#endif
    if (index == R_SPECTRUM_BINS) {
        sniprintf(buf, max_len, "%s", currentLanguage->spectrumCols);
        return 0;
    }
    if (index == R_SPECTRUM_JUMP) {
        sniprintf(buf, max_len, "%s", currentLanguage->spectrumJump);
        return 0;
    }
    if (index == R_SPECTRUM_VIEW) {
        sniprintf(buf, max_len, "%s", currentLanguage->spectrumView);
        return 0;
    }
    if (index == R_TX_CORR) {
        sniprintf(buf, max_len, "%s", currentLanguage->txFreqCorr);
        return 0;
    }
    if (index == R_MIC_GAIN) {
        sniprintf(buf, max_len, "%s", currentLanguage->micGain);
        return 0;
    }
    if (index == R_MIC_GAIN_DIG) {
        sniprintf(buf, max_len, "%s", currentLanguage->micGainDig);
        return 0;
    }
    if (index == R_MIC_NOISE) {
        sniprintf(buf, max_len, "%s", currentLanguage->micNoise);
        return 0;
    }
    sniprintf(buf, max_len, "%s", settings_radio_items[index]);
    return 0;
}

int _ui_getRadioValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_radio_num)
        return -1;

    /*
     * Offset / direction follow the edit-focus VFO (A or B), not the
     * silent DW RX side.
     */
    const channel_t *fch =
        (last_state.settings.dual_watch &&
         (last_state.dw_focus_b != last_state.dw_side_b))
            ? &last_state.dw_channel
            : &last_state.channel;

    // Only returning the sign
    if(index == R_DIRECTION)
    {
        buf[0] = (fch->tx_frequency >= fch->rx_frequency) ? '+' : '-';
        buf[1] = '\0';

        return 0;
    }

    // Return an x.y string
    uint32_t value  = 0;
    switch(index)
    {
        case R_OFFSET:
        {
            uint32_t txFreq = fch->tx_frequency;
            uint32_t rxFreq = fch->rx_frequency;

            // Yes, we're basically reinventing the abs() here. The problem is
            // that abs() works on signed integers and using it would mean
            // casting values back and forth between signed and unsigned.
            if(txFreq > rxFreq)
                value = txFreq - rxFreq;
            else
                value = rxFreq - txFreq;
        }
            break;

        case R_STEP:
            value = freq_steps[last_state.step_index];
            break;

        case R_DUAL_WATCH:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.dual_watch == DW_RECV ? "Recv" :
                      last_state.settings.dual_watch == DW_DISP ? "Disp" :
                      currentLanguage->off);
            return 0;

        case R_DW_HOLD:
        {
            static const char *holds[] = { "0.5 s", "1 s", "2 s" };
            uint8_t h = last_state.settings.dw_hold;
            if (h > DW_HOLD_2S)
                h = DW_HOLD_1S;
            sniprintf(buf, max_len, "%s", holds[h]);
            return 0;
        }
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
        case R_EXTENDED_RX:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.extendedRx ? currentLanguage->on :
                                                       currentLanguage->off);
            return 0;
        case R_TONE_BURST:
            sniprintf(buf, max_len, "%u Hz",
                      tone_burst_freq(last_state.settings.tone_burst));
            return 0;
#endif
        case R_SPECTRUM_BINS:
            sniprintf(buf, max_len, "%u",
                      (unsigned)spectrum_bins_sanitize(
                          last_state.settings.spectrum_bins));
            return 0;
        case R_SPECTRUM_JUMP:
        {
            uint8_t j = last_state.settings.spectrum_jump;

            if (j < SPECTRUM_JUMP_MIN || j > SPECTRUM_JUMP_MAX)
                j = SPECTRUM_JUMP_DEFAULT;
            sniprintf(buf, max_len, "%u", (unsigned)j);
            return 0;
        }
        case R_SPECTRUM_VIEW:
        {
            const char *v = currentLanguage->specViewSpectrum;

            if (last_state.settings.spectrum_view == SPEC_VIEW_WATERFALL)
                v = currentLanguage->specViewWaterfall;
            else if (last_state.settings.spectrum_view == SPEC_VIEW_BOTH)
                v = currentLanguage->specViewBoth;
            sniprintf(buf, max_len, "%s", v);
            return 0;
        }
        case R_TX_CORR:
            sniprintf(buf, max_len, "%+ld Hz",
                      (long) tx_freq_corr_hz(last_state.settings.txFreqCorr));
            return 0;
        case R_REVERSE:
        case R_MONO:
        {
            bool side_b = last_state.settings.dual_watch
                              ? last_state.dw_focus_b
                              : last_state.dw_side_b;
            bool on = freq_dir_get(side_b) ==
                      (index == R_REVERSE ? FREQ_DIR_REVERSE
                                          : FREQ_DIR_MONO);

            sniprintf(buf, max_len, "%s",
                      on ? currentLanguage->on : currentLanguage->off);
            return 0;
        }
        case R_MIC_NOISE:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.micNoiseOff ? currentLanguage->off
                                                      : currentLanguage->on);
            return 0;
        case R_MIC_GAIN:
        case R_MIC_GAIN_DIG:
        {
            bool dig = (index == R_MIC_GAIN_DIG);
            int g    = dig ? last_state.settings.micGainDig
                           : last_state.settings.micGain;

            if (g < (dig ? MIC_GAIN_DIG_MIN_DB : MIC_GAIN_MIN_DB) ||
                g > (dig ? MIC_GAIN_DIG_MAX_DB : MIC_GAIN_MAX_DB))
                g = 0;
            if (g == 0)
                sniprintf(buf, max_len, "0 dB");
            else
                sniprintf(buf, max_len, "%+d dB", g);
            return 0;
        }
    }

    uint32_t div    = 1;
    char     prefix = ' ';

    if(value >= 1000000)
    {
        prefix = 'M';
        div    = 1000000;
    }
    else if(value >= 1000)
    {
        prefix = 'k';
        div    = 1000;
    }

    // NOTE: casts are there only to squelch -Wformat warnings on the
    // sniprintf.
    char str[16];
    sniprintf(str, sizeof(str), "%u.%u", (unsigned int)(value / div),
                                        (unsigned int)(value % div));
    stripTrailingZeroes(str);
    sniprintf(buf, max_len, "%s%cHz", str, prefix);

    return 0;
}

static const channel_t *_ui_focusChannel(void);

#ifdef CONFIG_M17

int _ui_getM17EntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_m17_num) return -1;
    sniprintf(buf, max_len, "%s", settings_m17_items[index]);
    return 0;
}

static void _ui_identityText(char *buf, size_t len, const channel_t *ch);

int _ui_getM17ValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_m17_num)
        return -1;

    switch(index)
    {
        case M17_METATEXT:
            // limit display to 8 characters
            if (strlen(last_state.settings.M17_meta_text) > 7)
            {
                char tmp[8];
                memcpy(tmp, last_state.settings.M17_meta_text, 7);
                tmp[7] = 0;
                // append asterisk to indicate more characters than displayed
                sniprintf(buf, max_len, "%s*", tmp);
            }
            else
                sniprintf(buf, max_len, "%s", last_state.settings.M17_meta_text);
        break;

        case M17_CAN:
        {
            const channel_t *ch = _ui_focusChannel();

            if (ch->mode == OPMODE_M17)
                sniprintf(buf, max_len, "%u", (unsigned)ch->m17.txCan);
            else
                sniprintf(buf, max_len, "-");
            break;
        }
        case M17_CAN_RX:
            sniprintf(buf, max_len, "%s", (last_state.settings.m17_can_rx) ?
                                                           currentLanguage->on :
                                                           currentLanguage->off);
            break;
    }

    return 0;
}
#endif

#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
int _ui_getTetraEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= settings_tetra_num)
        return -1;

    sniprintf(buf, max_len, "%s", settings_tetra_items[index]);
    return 0;
}

int _ui_getTetraValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= settings_tetra_num)
        return -1;

    switch (index) {
        case T_AFC:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.tetraAfcOff ? currentLanguage->off
                                                      : currentLanguage->on);
            break;
    }

    return 0;
}
#endif

static const char *_ui_bandwidthName(uint8_t bw)
{
    if (bw == BW_12_5)
        return currentLanguage->bwNarrow;
    return (bw == BW_6_25) ? "6.25 kHz" : currentLanguage->bwWide;
}

/* "Off" in the language of the UI, "CTCSS", "DCS N" or "DCS I" */
static const char *_ui_toneTypeName(const fmInfo_t *fm, bool tx)
{
    fmToneType_t type = fm_tone_type(fm, tx);

    return (type == FM_TONE_OFF) ? currentLanguage->off
                                 : fm_tone_typeName(type);
}

int _ui_getFMEntryName(char* buf, uint8_t max_len, uint16_t index)
{
    if (index >= settings_fm_num)
        return -1;

    if (index == FM_Bandwidth)
        sniprintf(buf, max_len, "%s", currentLanguage->bandwidth);
    else
        sniprintf(buf, max_len, "%s", settings_fm_items[index]);
    return 0;
}

int _ui_getFMValueName(char* buf, uint8_t max_len, uint16_t index)
{
    if (index >= settings_fm_num)
        return -1;

    switch (index) {
        case FM_RxToneType:
        case FM_TxToneType:
            sniprintf(buf, max_len, "%s",
                      _ui_toneTypeName(&_ui_focusChannel()->fm,
                                       index == FM_TxToneType));
            break;

        case FM_RxToneCode:
        case FM_TxToneCode:
            fm_tone_text(buf, max_len, &_ui_focusChannel()->fm,
                         index == FM_TxToneCode);
            break;

        case FM_Bandwidth:
        {
            const channel_t *fch = _ui_focusChannel();
            sniprintf(buf, max_len, "%s",
                      _ui_bandwidthName(fch->bandwidth));
            break;
        }
    }

    return 0;
}

int _ui_getAccessibilityEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_accessibility_num) return -1;
    sniprintf(buf, max_len, "%s", settings_accessibility_items[index]);
    return 0;
}

int _ui_getAccessibilityValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= settings_accessibility_num) return -1;
    uint8_t value = 0;
    switch(index)
    {
        case A_LEVEL:
        {
            value = last_state.settings.vpLevel;
            switch (value)
            {
                case vpNone:
                    sniprintf(buf, max_len, "%s", currentLanguage->off);
                    break;
                case vpBeep:
                    sniprintf(buf, max_len, "%s", currentLanguage->beep);
                    break;
                default:
                                    sniprintf(buf, max_len, "%d", (value-vpBeep));
                    break;
            }
            break;
        }
        case A_PHONETIC:
            sniprintf(buf, max_len, "%s", last_state.settings.vpPhoneticSpell ? currentLanguage->on : currentLanguage->off);
            break;
        case A_MACRO_LATCH:
            sniprintf(buf, max_len, "%s", last_state.settings.macroMenuLatch ? currentLanguage->on : currentLanguage->off);
            break;
    }
    return 0;
}

int _ui_getBackupRestoreEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= backup_restore_num) return -1;
    sniprintf(buf, max_len, "%s", backup_restore_items[index]);
    return 0;
}

int _ui_getInfoEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if(index >= info_num) return -1;
    sniprintf(buf, max_len, "%s", info_items[index]);
    return 0;
}

int _ui_getInfoValueName(char *buf, uint8_t max_len, uint16_t index)
{
    const hwInfo_t* hwinfo = platform_getHwInfo();
    if(index >= info_num) return -1;
    switch(index)
    {
        case 0: // Git Version
            sniprintf(buf, max_len, "%s", GIT_VERSION);
            break;
        case 1: // Battery voltage
        {
            // Compute integer part and mantissa of voltage value, adding 50mV
            // to mantissa for rounding to nearest integer
            uint16_t volt  = (last_state.v_bat + 50) / 1000;
            uint16_t mvolt = ((last_state.v_bat - volt * 1000) + 50) / 100;
            sniprintf(buf, max_len, "%d.%dV", volt, mvolt);
        }
            break;
        case 2: // Battery charge
            sniprintf(buf, max_len, "%d%%", last_state.charge);
            break;
        case 3: // RSSI
            sniprintf(buf, max_len, "%"PRIi32"dBm", last_state.rssi);
            break;
        case 4: // Heap usage
            sniprintf(buf, max_len, "%dB", getHeapSize() - getCurrentFreeHeap());
            break;
        case 5: // Band
            sniprintf(buf, max_len, "%s %s", hwinfo->vhf_band ? currentLanguage->VHF : "", hwinfo->uhf_band ? currentLanguage->UHF : "");
            break;
        case 6: // VHF
            sniprintf(buf, max_len, "%d - %d", hwinfo->vhf_minFreq, hwinfo->vhf_maxFreq);
            break;
        case 7: // UHF
            sniprintf(buf, max_len, "%d - %d", hwinfo->uhf_minFreq, hwinfo->uhf_maxFreq);
            break;
        case 8: // LCD Type
            sniprintf(buf, max_len, "%d", hwinfo->hw_version);
            break;
        #ifdef PLATFORM_C62
        case 9: // Charge detection input: 400-1000 charging, above 1030 full
            sniprintf(buf, max_len, "%dmV", c62_chargeInputMv());
            break;
        case 10: // The same just before the radio was switched on
            if (c62_chargeOffMv() < 0)
                sniprintf(buf, max_len, "-");
            else
                sniprintf(buf, max_len, "%dmV", c62_chargeOffMv());
            break;
        #endif
        #ifdef PLATFORM_TTWRPLUS
        case 9: // Radio model
            strncpy(buf, sa8x8_getModel(), max_len);
            break;
        case 10: // Radio firmware version
        {
            // Get FW version string, skip the first nine chars ("sa8x8-fw/")
            uint8_t major, minor, patch, release;
            const char *fwVer = sa8x8_getFwVersion();

            sscanf(fwVer, "sa8x8-fw/v%hhu.%hhu.%hhu.r%hhu", &major, &minor, &patch, &release);
            sniprintf(buf, max_len,"v%hhu.%hhu.%hhu.r%hhu", major, minor, patch, release);
        }
            break;
        #endif
    }
    return 0;
}

int _ui_getBankName(char *buf, uint8_t max_len, uint16_t index)
{
    int result = 0;
    // First bank "All channels" is not read from flash
    if(index == 0)
    {
        strncpy(buf, currentLanguage->allChannels, max_len);
    }
    else
    {
        bankHdr_t bank;
        result = mem_bankHeader(&bank, index - 1);
        if(result != -1)
            sniprintf(buf, max_len, "%s", bank.name);
    }
    return result;
}

int _ui_getChannelName(char *buf, uint8_t max_len, uint16_t index)
{
    channel_t channel;
    int result = cps_readChannel(&channel, index);
    if(result != -1)
    {
        if (channel.name[0] != '\0')
            sniprintf(buf, max_len, "%03d %s", index + 1, channel.name);
        else
            sniprintf(buf, max_len, "%03d", index + 1);
    }
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    else if (index < MEM_CHANNELS)
    {
        sniprintf(buf, max_len, "%03d %s", index + 1,
                  currentLanguage->emptySlot);
        result = 0;
    }
#endif
    return result;
}

int _ui_getContactName(char *buf, uint8_t max_len, uint16_t index)
{
    contact_t contact;
    int result = cps_readContact(&contact, index);
    if(result != -1)
        sniprintf(buf, max_len, "%s", contact.name);
    return result;
}

void _ui_drawMenuTop(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Menu" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->menu);
    // Print menu entries
    _ui_drawMenuList(ui_state->menu_selected, _ui_getMenuTopEntryName);
}

void _ui_drawMenuBank(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Bank" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->banks);
    // Print bank entries
    _ui_drawMenuList(ui_state->menu_selected, _ui_getBankName);
#ifdef UI_OWN_BANKS
    ui_drawBanksOverlay(ui_state->menu_selected);
#endif
}

void _ui_drawMenuChannel(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Channel" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->channels);
    // Print channel entries
    _ui_drawMenuList(ui_state->menu_selected, _ui_getChannelName);
}

void _ui_drawMenuContacts(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Contacts" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->contacts);
    // Print contact entries
    _ui_drawMenuList(ui_state->menu_selected, _ui_getContactName);
}

#ifdef CONFIG_GPS
void _ui_drawMenuGPS()
{
    char *fix_buf, *type_buf;
    gfx_clearScreen();
    // Print "GPS" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->gps);
    point_t fix_pos = {layout.line2_pos.x, CONFIG_SCREEN_HEIGHT * 2 / 5};
    // Print GPS status, if no fix, hide details
    if(!last_state.gpsDetected)
        gfx_print(fix_pos, layout.line3_large_font, TEXT_ALIGN_CENTER,
                  color_white, currentLanguage->noGps);
    else if(!last_state.settings.gps_enabled)
        gfx_print(fix_pos, layout.line3_large_font, TEXT_ALIGN_CENTER,
                  color_white, currentLanguage->gpsOff);
    else if (last_state.gps_data.fix_quality == FIX_QUALITY_NO_FIX)
        gfx_print(fix_pos, layout.line3_large_font, TEXT_ALIGN_CENTER,
                  color_white, currentLanguage->noFix);
    else if (last_state.gps_data.fix_quality == FIX_QUALITY_ESTIMATED)
        gfx_print(fix_pos, layout.line3_large_font, TEXT_ALIGN_CENTER,
                  color_white, currentLanguage->fixLost);
    else
    {
        switch(last_state.gps_data.fix_quality)
        {
            case FIX_QUALITY_GPS:
                fix_buf = "GPS";
                break;
            case FIX_QUALITY_DGPS:
                fix_buf = "DGPS";
                break;
            case FIX_QUALITY_PPS:
                fix_buf = "PPS";
                break;
            case FIX_QUALITY_RTK:
            case FIX_QUALITY_RTK_FLOAT:
                fix_buf = "RTK";
                break;
            default:
                fix_buf = (char*)currentLanguage->error;
                break;
        }

        switch(last_state.gps_data.fix_type)
        {
            case FIX_TYPE_NOT_AVAIL:
                type_buf = "";
                break;
            case FIX_TYPE_2D:
                type_buf = "2D";
                break;
            case FIX_TYPE_3D:
                type_buf = "3D";
                break;
            default:
                type_buf = (char*)currentLanguage->error;
                break;
        }
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  color_white, fix_buf);

        // Convert from signed longitude, to unsigned + direction
        int32_t latitude     = abs(last_state.gps_data.latitude);
        uint8_t latitude_int = latitude / 1000000;
        int32_t latitude_dec = latitude % 1000000;
        char *direction_lat  = (last_state.gps_data.latitude < 0) ? "S     " : "N     ";

        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  color_white, direction_lat);
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  color_white, "%d.%.6d", latitude_int, latitude_dec);
        gfx_print(layout.line2_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  color_white, type_buf);

        // Convert from signed longitude, to unsigned + direction
        int32_t longitude     = abs(last_state.gps_data.longitude);
        uint8_t longitude_int = longitude / 1000000;
        int32_t longitude_dec = longitude % 1000000;
        char *direction_lon   = (last_state.gps_data.longitude < 0) ? "W     " : "E     ";

        gfx_print(layout.line2_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  color_white, direction_lon);
        gfx_print(layout.line2_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  color_white, "%d.%.6d", longitude_int, longitude_dec);
        gfx_print(layout.bottom_pos, layout.bottom_font, TEXT_ALIGN_CENTER,
                  color_white, "S %dkm/h  A %dm",
                  last_state.gps_data.speed,
                  last_state.gps_data.altitude);
    }
    // Draw compass
    point_t compass_pos = {layout.horizontal_pad * 2, CONFIG_SCREEN_HEIGHT / 2};
    gfx_drawGPScompass(compass_pos,
                       CONFIG_SCREEN_WIDTH / 9 + 2,
                       last_state.gps_data.tmg_true,
                       last_state.gps_data.fix_quality != 0 &&
                       last_state.gps_data.fix_quality != 6);
    // Draw satellites bar graph
    point_t bar_pos = {layout.line3_large_pos.x + CONFIG_SCREEN_WIDTH * 1 / 3, CONFIG_SCREEN_HEIGHT / 2};
    gfx_drawGPSgraph(bar_pos,
                     (CONFIG_SCREEN_WIDTH * 2 / 3) - layout.horizontal_pad,
                     CONFIG_SCREEN_HEIGHT / 3,
                     last_state.gps_data.satellites,
                     last_state.gps_data.active_sats);
}
#endif

void _ui_drawMenuSettings(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Settings" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->settings);
    // Print menu entries
    _ui_drawMenuList(ui_state->menu_selected, _ui_getSettingsEntryName);
}

static int _ui_getKeyEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= KEY_ACT_KEYS)
        return -1;
    sniprintf(buf, max_len, "Key %u", (unsigned)key_action_digit(index));
    return 0;
}

static int _ui_getKeyValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= KEY_ACT_KEYS)
        return -1;
    sniprintf(buf, max_len, "%s",
              key_action_name(key_action_get(&last_state.settings,
                                             key_action_digit(index))));
    return 0;
}

void _ui_drawSettingsKeys(ui_state_t* ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "Key Shortcuts");
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getKeyEntryName, _ui_getKeyValueName);
}

/*
 * The action of one key, picked in a list that turns: the choice large
 * in the middle, the two before and the two after it small.
 */
void _ui_drawSettingsKeyEdit(uint8_t digit, keyAction_t act)
{
    const uint16_t top = layout.top_h;
    const uint16_t h = (uint16_t)(CONFIG_SCREEN_HEIGHT - top);
    const uint16_t mid_h = (uint16_t)(h * 3 / 10);
    const uint16_t row_h = (uint16_t)((h - mid_h) / 4);
    uint16_t y = top;

    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "Key %u, long press", (unsigned)digit);

    for (int i = -2; i <= 2; i++)
    {
        uint16_t rh = (i == 0) ? mid_h : row_h;
        fontSize_t fs = (i == 0) ? FONT_SIZE_12PT
                      : (i == -1 || i == 1) ? FONT_SIZE_8PT : FONT_SIZE_6PT;
        color_t col = (i == -2 || i == 2) ? ui_theme()->text_dim
                                          : ui_theme()->text_soft;
        char buf[MAX_ENTRY_LEN];
        uint8_t asc;

        sniprintf(buf, sizeof(buf), "%s",
                  key_action_name(key_action_step(act, i)));
        if (i == 0)
        {
            col = ui_drawSelection((int16_t)y, rh, false);
            announceMenuItemIfNeeded(buf, NULL, false);
        }
        ui_fitText(buf, fs, CONFIG_SCREEN_WIDTH - 8);
        asc = gfx_getFontAscent(fs);
        gfx_print((point_t){ 0, (int16_t)(y + (rh + asc) / 2 - 1) }, fs,
                  TEXT_ALIGN_CENTER, col, "%s", buf);
        y = (uint16_t)(y + rh);
    }
}

void _ui_drawMenuBackupRestore(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Backup & Restore" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->backupAndRestore);
    // Print menu entries
    _ui_drawMenuList(ui_state->menu_selected, _ui_getBackupRestoreEntryName);
}

void _ui_drawMenuBackup(ui_state_t* ui_state)
{
    (void) ui_state;

    gfx_clearScreen();
    // Print "Flash Backup" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->flashBackup);
    // Print backup message
    point_t line = layout.line2_pos;
    gfx_print(line, FONT_SIZE_8PT, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->connectToRTXTool);
    line.y += 18;
    gfx_print(line, FONT_SIZE_8PT, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->toBackupFlashAnd);
    line.y += 18;
    gfx_print(line, FONT_SIZE_8PT, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->pressPTTToStart);

   if (!platform_getPttStatus())
        return;

    state.devStatus     = DATATRANSFER;
    state.backup_eflash = true;
}

void _ui_drawMenuRestore(ui_state_t* ui_state)
{
    (void) ui_state;

    gfx_clearScreen();
    // Print "Flash Restore" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->flashRestore);
    // Print backup message
    point_t line = layout.line2_pos;
    gfx_print(line, FONT_SIZE_8PT, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->connectToRTXTool);
    line.y += 18;
    gfx_print(line, FONT_SIZE_8PT, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->toRestoreFlashAnd);
    line.y += 18;
    gfx_print(line, FONT_SIZE_8PT, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->pressPTTToStart);

    if (!platform_getPttStatus())
        return;

    state.devStatus      = DATATRANSFER;
    state.restore_eflash = true;
}

void _ui_drawMenuInfo(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Info" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->info);
    // Print menu entries
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected, _ui_getInfoEntryName,
                           _ui_getInfoValueName);
}

void _ui_drawMenuAbout(ui_state_t* ui_state)
{
    gfx_clearScreen();

    point_t logo_pos;
    if(CONFIG_SCREEN_HEIGHT >= 100)
    {
        logo_pos.x = 0;
        logo_pos.y = CONFIG_SCREEN_HEIGHT / 5;
        gfx_print(logo_pos, FONT_SIZE_12PT, TEXT_ALIGN_CENTER, yellow_fab413,
                  "O P N\nR T X");
    }
    else
    {
        logo_pos.x = layout.horizontal_pad;
        logo_pos.y = layout.line3_large_h;
        gfx_print(logo_pos, layout.line3_large_font, TEXT_ALIGN_CENTER,
                  yellow_fab413, currentLanguage->openRTX);
    }

    point_t pos = {CONFIG_SCREEN_WIDTH / 7, CONFIG_SCREEN_HEIGHT - (layout.menu_h * 3) - 5};
    uint8_t entries_in_screen = (CONFIG_SCREEN_HEIGHT - 1 - pos.y) / layout.menu_h + 1;
    uint8_t max_scroll = author_num - entries_in_screen;

    if(ui_state->menu_selected >= max_scroll)
        ui_state->menu_selected = max_scroll;

    for(uint8_t item = 0; item < entries_in_screen; item++)
    {
        uint8_t elem = ui_state->menu_selected + item;
        gfx_print(pos, layout.menu_font, TEXT_ALIGN_LEFT, color_white, authors[elem]);
        pos.y += layout.menu_h;
    }
}

void _ui_drawSettingsDisplay(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Display" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->display);
    // Print display settings entries
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected, _ui_getDisplayEntryName,
                           _ui_getDisplayValueName);
}

#ifdef CONFIG_GPS
void _ui_drawSettingsGPS(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "GPS Settings" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->gpsSettings);
    // Print display settings entries
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getSettingsGPSEntryName,
                          _ui_getSettingsGPSValueName);
}
#endif

#ifdef CONFIG_RTC
void _ui_drawSettingsTimeDate()
{
    gfx_clearScreen();
    datetime_t local_time = utcToLocalTime(last_state.time,
                                           last_state.settings.utc_timezone);
    // Print "Time&Date" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->timeAndDate);
    // Print current time and date
    gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "%02d/%02d/%02d",
              local_time.date, local_time.month, local_time.year);
    gfx_print(layout.line3_large_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "%02d:%02d:%02d",
              local_time.hour, local_time.minute, local_time.second);
}

void _ui_drawSettingsTimeDateSet(ui_state_t* ui_state)
{
    (void) last_state;

    gfx_clearScreen();
    // Print "Time&Date" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->timeAndDate);
    if(ui_state->input_position <= 0)
    {
        strcpy(ui_state->new_date_buf, "__/__/__");
        strcpy(ui_state->new_time_buf, "__:__:00");
    }
    else
    {
        char input_char = ui_state->input_number + '0';
        // Insert date digit
        if(ui_state->input_position <= 6)
        {
            uint8_t pos = ui_state->input_position -1;
            // Skip "/"
            if(ui_state->input_position > 2) pos += 1;
            if(ui_state->input_position > 4) pos += 1;
            ui_state->new_date_buf[pos] = input_char;
        }
        // Insert time digit
        else
        {
            uint8_t pos = ui_state->input_position -7;
            // Skip ":"
            if(ui_state->input_position > 8) pos += 1;
            ui_state->new_time_buf[pos] = input_char;
        }
    }
    gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, ui_state->new_date_buf);
    gfx_print(layout.line3_large_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, ui_state->new_time_buf);
}
#endif

#ifdef CONFIG_M17
void _ui_drawSettingsM17(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "M17 Settings" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->m17settings);
    if((ui_state->edit_meta_text) && (ui_state->menu_selected == M17_METATEXT))
    {
        const uint8_t BOX_PAD = 2;
        uint16_t rect_width = CONFIG_SCREEN_WIDTH - (layout.horizontal_pad * 2);
        uint16_t rect_height = (CONFIG_SCREEN_HEIGHT - (layout.top_h + layout.bottom_h))/2;
        point_t rect_origin = {(CONFIG_SCREEN_WIDTH - rect_width) / 2,
            (CONFIG_SCREEN_HEIGHT - rect_height) / 2};

        gfx_printLine(1, 4, layout.top_h, CONFIG_SCREEN_HEIGHT - layout.bottom_h,
                    layout.horizontal_pad, layout.menu_font,
                    TEXT_ALIGN_LEFT, color_white, currentLanguage->metaText);
        gfx_drawRect(rect_origin, rect_width, rect_height, color_white, false);

        // Print the M17 meta text being typed inside the box, shifted up so
        // that the character being edited stays visible once the text grows
        // past the bottom of the box. Left alignment is required: the scroll
        // offset is computed from the same wrap decisions gfx_measureText()
        // makes, and those only match the rendered layout for left-aligned
        // text.
        uint8_t font_h    = gfx_getFontHeight(layout.message_font);
        int16_t text_x    = rect_origin.x + BOX_PAD;
        uint16_t max_x    = rect_origin.x + rect_width - BOX_PAD;
        int16_t clip_top  = rect_origin.y + 1;
        int16_t clip_bot  = rect_origin.y + rect_height - 1;
        int16_t scroll    = gfx_scrollOffsetForCursor(layout.message_font,
                                ui_state->new_meta_text,
                                ui_state->input_position, text_x, max_x,
                                clip_bot - clip_top);
        point_t text_start = {text_x, clip_top + font_h - scroll};

        gfx_printBufferClipped(text_start, layout.message_font, TEXT_ALIGN_LEFT,
                               color_white, ui_state->new_meta_text, max_x,
                               clip_top, clip_bot);
    }
    else
    {
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected, _ui_getM17EntryName,
                              _ui_getM17ValueName);
    }
}
#endif

#if defined(CONFIG_TETRA_AFC) && !defined(CONFIG_TETRA)
void _ui_drawSettingsTetra(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER, color_white,
              "TETRA");
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getTetraEntryName, _ui_getTetraValueName);
}
#endif

void _ui_drawSettingsFM(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "FM Settings" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER, color_white,
              currentLanguage->fm);
    // Print FM settings entries
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected, _ui_getFMEntryName,
                          _ui_getFMValueName);
}

void _ui_drawSettingsAccessibility(ui_state_t* ui_state)
{
    gfx_clearScreen();
    // Print "Accessibility" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->accessibility);
    // Print accessibility settings entries
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected, _ui_getAccessibilityEntryName,
                           _ui_getAccessibilityValueName);
}

void _ui_drawSettingsReset2Defaults(ui_state_t* ui_state)
{
    (void) ui_state;

    static int drawcnt = 0;
    static long long lastDraw = 0;

    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->resetToDefaults);

    // Make text flash yellow once every 1s
    color_t textcolor = drawcnt % 2 == 0 ? color_white : yellow_fab413;
    gfx_printLine(1, 4, layout.top_h, CONFIG_SCREEN_HEIGHT - layout.bottom_h,
                  layout.horizontal_pad, layout.top_font,
                  TEXT_ALIGN_CENTER, textcolor, currentLanguage->toReset);
    gfx_printLine(2, 4, layout.top_h, CONFIG_SCREEN_HEIGHT - layout.bottom_h,
                  layout.horizontal_pad, layout.top_font,
                  TEXT_ALIGN_CENTER, textcolor, currentLanguage->pressEnterTwice);

    if((getTick() - lastDraw) > 1000)
    {
        drawcnt++;
        lastDraw = getTick();
    }

    drawcnt++;
}

void _ui_drawSettingsRadio(ui_state_t* ui_state)
{
    gfx_clearScreen();

    // Print "Radio Settings" on top bar
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->radioSettings);

    // Handle the special case where a frequency is being input
    if ((ui_state->menu_selected == R_OFFSET) && (ui_state->edit_mode))
    {
        char buf[17] = { 0 };
        uint16_t rect_width = CONFIG_SCREEN_WIDTH - (layout.horizontal_pad * 2);
        uint16_t rect_height = (CONFIG_SCREEN_HEIGHT - (layout.top_h + layout.bottom_h))/2;
        point_t rect_origin = {(CONFIG_SCREEN_WIDTH - rect_width) / 2,
                               (CONFIG_SCREEN_HEIGHT - rect_height) / 2};

        gfx_drawRect(rect_origin, rect_width, rect_height, color_white, false);

        // Print frequency with the most sensible unit
        char     prefix = ' ';
        uint32_t div    = 1;
        if(ui_state->new_offset >= 1000000)
        {
            prefix = 'M';
            div    = 1000000;
        }
        else if(ui_state->new_offset >= 1000)
        {
            prefix = 'k';
            div    = 1000;
        }

        // NOTE: casts are there only to squelch -Wformat warnings on the
        // sniprintf.
        sniprintf(buf, sizeof(buf), "%u.%u", (unsigned int)(ui_state->new_offset / div),
                                            (unsigned int)(ui_state->new_offset % div));
        stripTrailingZeroes(buf);

        gfx_printLine(1, 1, layout.top_h, CONFIG_SCREEN_HEIGHT - layout.bottom_h,
                      layout.horizontal_pad, layout.input_font,
                      TEXT_ALIGN_CENTER, color_white, "%s%cHz", buf, prefix);
    }
    else
    {
        // Print radio settings entries
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected, _ui_getRadioEntryName,
                               _ui_getRadioValueName);
    }
}

/**
 * VFO currently edited. In dual watch this is the focus side, not the
 * side the receiver happens to be listening to.
 */
static const channel_t *_ui_focusChannel(void)
{
    if (last_state.settings.dual_watch &&
        (last_state.dw_focus_b != last_state.dw_side_b))
        return &last_state.dw_channel;
    return &last_state.channel;
}

void _ui_drawMacroTop()
{
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
                color_white, currentLanguage->macroMenu);
    if (macro_latched)
    {
        gfx_drawSymbol(layout.top_pos, layout.top_symbol_size, TEXT_ALIGN_LEFT,
                       color_white, SYMBOL_ALPHA_M_BOX_OUTLINE);
    }
    if(last_state.settings.gps_enabled)
    {
        if(last_state.gps_data.fix_quality > 0)
        {
            gfx_drawSymbol(layout.top_pos, layout.top_symbol_size, TEXT_ALIGN_RIGHT,
                           color_white, SYMBOL_CROSSHAIRS_GPS);
        }
        else
        {
            gfx_drawSymbol(layout.top_pos, layout.top_symbol_size, TEXT_ALIGN_RIGHT,
                           color_white, SYMBOL_CROSSHAIRS);
        }
    }
}

/*
 * One of the three cells of a quick menu row: the key in yellow, then
 * its value, cut to the cell so it never runs into the next one.
 */
static void _ui_macroCell(point_t row, uint8_t col, char key,
                          const char *val)
{
    const uint16_t cell = CONFIG_SCREEN_WIDTH / 3;
    point_t  p = { (int16_t)(layout.line1_pos.x + col * cell), row.y };
    char     buf[12];
    char     k[2] = { key, '\0' };
    uint16_t kw = gfx_getTextWidth(layout.top_font, k);
    uint16_t room = (uint16_t)(cell - kw - 2);
    size_t   n;

    gfx_print(p, layout.top_font, TEXT_ALIGN_LEFT, yellow_fab413, "%s", k);
    sniprintf(buf, sizeof(buf), "%s", val);
    n = strlen(buf);
    while (n > 0 && gfx_getTextWidth(layout.top_font, buf) > room)
        buf[--n] = '\0';
    p.x = (int16_t)(p.x + kw + 1);
    gfx_print(p, layout.top_font, TEXT_ALIGN_LEFT, color_white, "%s", buf);
}

/* Short name of a mode, for the quick menu and its notices. */
const char *_ui_macroModeName(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_FM:    return "FM";
        case OPMODE_AM:    return "AM";
        case OPMODE_USB:   return "USB";
        case OPMODE_LSB:   return "LSB";
        case OPMODE_DMR:   return "DMR";
#ifdef CONFIG_P25_RX
        case OPMODE_P25:   return "P25";
#endif
        case OPMODE_M17:   return "M17";
        case OPMODE_TETRA: return "TETRA";
        case OPMODE_AUTO:  return "Auto";
        case OPMODE_DSTAR: return "DSTAR";
        case OPMODE_NXDN:  return "NXDN";
        case OPMODE_DPMR:  return "dPMR";
        case OPMODE_YSF:   return "C4FM";
        default:           return "";
    }
}

/*
 * Rows 1 and 2 of the quick menu outside FM, three fixed cells a row:
 * the keys of the mode, then 4, 5 mode, 6 power. A value too long for
 * its cell is cut (a DMR talkgroup used to cover the power).
 */
static void _ui_macroRowsOther(const channel_t *ch, point_t row2)
{
    point_t row1 = layout.line1_pos;
    char    v[12];
    char    pw[16];

    switch (ch->mode)
    {
        case OPMODE_DMR:
            _ui_macroCell(row1, 0, '1', ((ch->nxdn_96 & 0x90u) == 0x90u)
                                            ? "Priv" : "Grp");
            _ui_macroCell(row1, 1, '2', "TG-");
            _ui_macroCell(row1, 2, '3', "TG+");
            sniprintf(v, sizeof(v), "TS%u",
                      ((ch->nxdn_96 & 0xA0u) == 0xA0u) ? 1u : 2u);
            _ui_macroCell(row2, 0, '4', v);
            break;
        case OPMODE_NXDN:
            /* RAN: 1 up, the arrows down / up. */
            sniprintf(v, sizeof(v), "RAN%u", ch->nxdn_ran);
            _ui_macroCell(row1, 0, '1', v);
            _ui_macroCell(row1, 1, '2', "TG-");
            _ui_macroCell(row1, 2, '3', "TG+");
            _ui_macroCell(row2, 0, '4',
                          (ch->nxdn_96 & 0x40u) ? "12.5k" : "6.25k");
            break;
        case OPMODE_YSF:
        {
            static const char *dt[] = { "V/D1", "DN", "DN", "VW" };

            _ui_macroCell(row1, 0, '1', dt[ysf_dt_usable(ch->ysf_dt)]);
            _ui_macroCell(row1, 1, '2', "DG-");
            _ui_macroCell(row1, 2, '3', "DG+");
            _ui_macroCell(row2, 0, '4', ch->ysf_narrow ? "Narr" : "Wide");
            break;
        }
        case OPMODE_DPMR:
            _ui_macroCell(row1, 1, '2', "ID-");
            _ui_macroCell(row1, 2, '3', "ID+");
            _ui_macroCell(row2, 0, '4', "");
            break;
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
            /* 1: NAC any / $293, 2 and 3: talkgroup */
            if (ch->nxdn_src != 0 && ch->nxdn_src <= 0xFFFu)
                sniprintf(v, sizeof(v), "N%03X", (unsigned) ch->nxdn_src);
            else
                sniprintf(v, sizeof(v), "NAny");
            _ui_macroCell(row1, 0, '1', v);
            _ui_macroCell(row1, 1, '2', "TG-");
            _ui_macroCell(row1, 2, '3', "TG+");
            _ui_macroCell(row2, 0, '4', "");
            break;
#endif
        default:
            _ui_macroCell(row2, 0, '4', "");
            break;
    }
    _ui_macroCell(row2, 1, '5', _ui_macroModeName(ch->mode));
    if ((ch->power % 1000) / 100 == 0)
        sniprintf(pw, sizeof(pw), "%uW", (unsigned)(ch->power / 1000));
    else
        sniprintf(pw, sizeof(pw), "%u.%uW", (unsigned)(ch->power / 1000),
                  (unsigned)((ch->power % 1000) / 100));
    _ui_macroCell(row2, 2, '6', pw);
}

bool _ui_drawMacroMenu(ui_state_t* ui_state)
{
    const channel_t *ch = _ui_focusChannel();

    // Header
    _ui_drawMacroTop();
    if (last_state.settings.dual_watch)
    {
        gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  last_state.dw_focus_b ? color_orange : color_blue,
                  "%s", last_state.dw_focus_b ? "B" : "A");
    }
#if !defined(CONFIG_UI_NO_KEYBOARD)
    if (ch->mode != OPMODE_FM)
    {
        point_t row2 = {layout.line1_pos.x, layout.line1_pos.y +
                        (layout.line3_large_pos.y - layout.line1_pos.y)/2};

        _ui_macroRowsOther(ch, row2);
        goto third_row;
    }
#endif
    // First row
    if (ch->mode == OPMODE_FM)
    {
/*
 * If we have a keyboard installed draw all numbers, otherwise draw only the
 * currently selected number.
 */
#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 0)
#endif  // CONFIG_UI_NO_KEYBOARD
            gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                      yellow_fab413, "1");
        if (ch->mode == OPMODE_FM)
        {
            char encdec_str[9]  = {0};
            sniprintf(encdec_str, 9, "  %s",
                    _ui_getToneEnabledString(
                        fm_tone_type(&ch->fm, true) != FM_TONE_OFF,
                        fm_tone_type(&ch->fm, false) != FM_TONE_OFF,
                        true));

            gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                      color_white, encdec_str);
            char tone_str[8];

            fm_tone_text(tone_str, sizeof(tone_str), &ch->fm,
                         fm_tone_mainSide(&ch->fm));
            gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                      color_white, "       %s", tone_str);
#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 1)
#endif // CONFIG_UI_NO_KEYBOARD
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  yellow_fab413, "2");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  color_white,   "       T-");
    }
#ifdef CONFIG_M17
    else if (ch->mode == OPMODE_M17)
    {
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  yellow_fab413, "1");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  color_white, "          ");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  yellow_fab413, "2");
    }
#endif
#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 2)
#endif  // CONFIG_UI_NO_KEYBOARD
            gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                      yellow_fab413, "3        ");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  color_white, " T+");
    }
#ifdef CONFIG_M17
    else if (ch->mode == OPMODE_M17)
    {
        char encdec_str[9] = "        ";
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  color_white, encdec_str);
    }
#endif

#ifdef CONFIG_YSF
    /* C4FM: 1 data type, 2 / 3 DG-ID down / up (RX and TX together). */
    if (ch->mode == OPMODE_YSF)
    {
        static const char *dt[] = { "V/D1", "DN", "DN", "VW" };

        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  yellow_fab413, "1");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  color_white, "  %s", dt[ysf_dt_usable(ch->ysf_dt)]);
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  yellow_fab413, "2");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  color_white, "       DG-");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  yellow_fab413, "3        ");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  color_white, " DG+");
    }
#endif
#ifdef CONFIG_DMR
    /* DMR: 1 group / private call, 2 / 3 colour code down / up. */
    if (ch->mode == OPMODE_DMR)
    {
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  yellow_fab413, "1");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_LEFT,
                  color_white, "  %s",
                  ((ch->nxdn_96 & 0x90u) == 0x90u) ? "Priv" : "Grp");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  yellow_fab413, "2");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_CENTER,
                  color_white, "       CC-");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  yellow_fab413, "3        ");
        gfx_print(layout.line1_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  color_white, " CC+");
    }
#endif

    // Second row
    // Calculate symmetric second row position, line2_pos is asymmetric like main screen
    point_t pos_2 = {layout.line1_pos.x, layout.line1_pos.y +
                    (layout.line3_large_pos.y - layout.line1_pos.y)/2};

#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 3)
#endif // CONFIG_UI_NO_KEYBOARD
    gfx_print(pos_2, layout.top_font, TEXT_ALIGN_LEFT,
              yellow_fab413, "4");

    if (ch->mode == OPMODE_FM)
    {
        char bw_str[12] = { 0 };
        switch (ch->bandwidth)
        {
            case BW_12_5:
                sniprintf(bw_str, 12, "  BW12.5");
                break;
            case BW_6_25:
                sniprintf(bw_str, 12, "  BW6.25");
                break;
            default:
                sniprintf(bw_str, 12, "  BW   25");
                break;
        }

        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_LEFT,
                  color_white, bw_str);
    }
#ifdef CONFIG_NXDN
    else if (ch->mode == OPMODE_NXDN)
    {
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_LEFT, color_white,
                  (ch->nxdn_96 & 0x40u) ? "  12.5k" : "  6.25k");
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                  "R%u", ch->nxdn_ran);
    }
#endif
#ifdef CONFIG_YSF
    else if (ch->mode == OPMODE_YSF)
    {
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_LEFT, color_white,
                  ch->ysf_narrow ? "  Narrow" : "    Wide");
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                  "DG%u", ch->ysf_tx_dgid);
    }
#endif
#ifdef CONFIG_DMR
    else if (ch->mode == OPMODE_DMR)
    {
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_LEFT, color_white,
                  "  TS%u CC%u", (((ch->nxdn_96 & 0xA0u) == 0xA0u) ? 1u : 2u),
                  (ch->nxdn_96 & 0x80u) ? (unsigned) (ch->nxdn_96 & 15u)
                                        : 1u);
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_RIGHT, color_white,
                  "TG%lu", (unsigned long) ch->dpmr_called);
    }
#endif
#ifdef CONFIG_M17
    else if (ch->mode == OPMODE_M17)
    {
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_LEFT,
                  color_white, "       ");

    }
#endif

#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 4)
#endif // CONFIG_UI_NO_KEYBOARD
    gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER,
              yellow_fab413, "5");

    char mode_str[12] = "";
    switch(ch->mode)
    {
        case OPMODE_FM:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white, "         FM");
            break;
        case OPMODE_AM:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "         AM");
            break;
        case OPMODE_USB:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "        USB");
            break;
        case OPMODE_LSB:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "        LSB");
            break;
        case OPMODE_DMR:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white, "          DMR");
            break;
#ifdef CONFIG_M17
        case OPMODE_M17:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white, "          M17");
            break;
#endif
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white, "          T");
            break;
#endif
#ifdef CONFIG_DVAUTO
        case OPMODE_AUTO:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "        Auto");
            break;
#endif
#ifdef CONFIG_DSTAR
        case OPMODE_DSTAR:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "       DSTAR");
            break;
#endif
#ifdef CONFIG_NXDN
        case OPMODE_NXDN:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "        NXDN");
            break;
#endif
#ifdef CONFIG_DPMR
        case OPMODE_DPMR:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "        dPMR");
            break;
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
            gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER, color_white,
                      "         P25");
            break;
#endif
    }

    gfx_print(pos_2, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, mode_str);

#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 5)
#endif // CONFIG_UI_NO_KEYBOARD
    gfx_print(pos_2, layout.top_font, TEXT_ALIGN_RIGHT,
              yellow_fab413, "6        ");

    // Compute x.y format for TX power avoiding to pull in floating point math.
    // Remember that power is expressed in mW!
    unsigned int power_int = (ch->power / 1000);
    unsigned int power_dec = (ch->power % 1000) / 100;

    if (power_dec == 0)
    {
        // Print power output as an integer without a decimal (i.e "5W")
        gfx_print(pos_2, layout.top_font, TEXT_ALIGN_RIGHT,
                  color_white, "%dW", power_int);
    }
    else
    {
        // Smaller font to fit larger strings on screen (i.e "2.5W")
        gfx_print(pos_2, layout.top_font - 1, TEXT_ALIGN_RIGHT,
                  color_white, "%d.%dW", power_int, power_dec);
    }

#if !defined(CONFIG_UI_NO_KEYBOARD)
third_row:
#endif
    // Third row
#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 6)
#endif // CONFIG_UI_NO_KEYBOARD
    gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_LEFT,
              yellow_fab413, "7");
#ifdef CONFIG_SCREEN_BRIGHTNESS
    gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_LEFT,
              color_white, "  B-");
    gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_LEFT,
              color_white, "       %5d",
              state.settings.brightness);
#endif

#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 7)
#endif // CONFIG_UI_NO_KEYBOARD
    gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_CENTER,
              yellow_fab413, "8");
#ifdef CONFIG_SCREEN_BRIGHTNESS
    gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "        B+");
#endif

#if defined(CONFIG_UI_NO_KEYBOARD)
        if (ui_state->macro_menu_selected == 8)
#endif // CONFIG_UI_NO_KEYBOARD
    gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_RIGHT,
              yellow_fab413, "9        ");
    if( ui_state->input_locked == true )
        gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                  color_white, "Unlk");
    else
        gfx_print(layout.line3_large_pos, layout.top_font, TEXT_ALIGN_RIGHT,
                    color_white, "Lck");

    // Draw S-meter bar
    _ui_drawMainBottom();
    return true;
}

void _ui_drawChannelSave(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->saveChannel);
    gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "CH %03d", ui_state->save_channel_index + 1);
    gfx_print(layout.line3_large_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "%s", ui_state->new_channel_name);
}

#ifdef CONFIG_TETRA
static const channel_t *_ui_tetraFocusCh(void)
{
    return _ui_focusChannel();
}

static int _ui_getTetraEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    const char *names[] = {
        currentLanguage->listenAll,
        currentLanguage->activeList,
        currentLanguage->groups,
        currentLanguage->groupLists,
        "ISSI",
        "GSSI",
    };
    if (index >= T_NUM)
        return -1;
#ifdef CONFIG_TETRA_AFC
    if (index == T_AFC)
    {
        sniprintf(buf, max_len, "AFC");
        return 0;
    }
#endif
    sniprintf(buf, max_len, "%s", names[index]);
    return 0;
}

static int _ui_getTetraValueName(char *buf, uint8_t max_len, uint16_t index)
{
    const channel_t *ch = _ui_tetraFocusCh();

    switch (index)
    {
        case T_LISTEN_ALL:
            sniprintf(buf, max_len, "%s",
                      ch->tetra.listen_all ?
                      currentLanguage->on : currentLanguage->off);
            break;
        case T_LIST:
        {
            uint8_t li = ch->tetra.list_index;
            if (li == 0 || li > TETRA_LIST_MAX)
            {
                sniprintf(buf, max_len, "%s", currentLanguage->noList);
            }
            else if (last_state.tetra_lists[li - 1].name[0] != '\0')
            {
                sniprintf(buf, max_len, "%.12s",
                          last_state.tetra_lists[li - 1].name);
            }
            else
            {
                sniprintf(buf, max_len, "%u", li);
            }
            break;
        }
        case T_GROUPS:
        case T_LISTS:
            buf[0] = '\0';
            break;
        case T_ISSI:
            sniprintf(buf, max_len, "%lu",
                      (unsigned long)ch->tetra.issi);
            break;
        case T_GSSI:
            if (chan_dst_tetraGssi(ch) == 0)
                sniprintf(buf, max_len, "%s", currentLanguage->off);
            else
                sniprintf(buf, max_len, "%lu",
                          (unsigned long)chan_dst_tetraGssi(ch));
            break;
#ifdef CONFIG_TETRA_AFC
        case T_AFC:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.tetraAfcOff ?
                      currentLanguage->off : currentLanguage->on);
            break;
#endif
        default:
            return -1;
    }
    return 0;
}

static int _ui_getTetraGroupEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= TETRA_GROUP_MAX)
        return -1;

    const tetraGroup_t *g = &last_state.tetra_groups[index];

    if (g->gssi == 0)
        sniprintf(buf, max_len, "%u %s", index + 1,
                  currentLanguage->emptySlot);
    else if (g->name[0] != '\0')
        sniprintf(buf, max_len, "%u %s", index + 1, g->name);
    else
        sniprintf(buf, max_len, "%u %lu", index + 1,
                  (unsigned long)g->gssi);
    return 0;
}

static int _ui_getTetraGroupValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= TETRA_GROUP_MAX)
        return -1;

    const tetraGroup_t *g = &last_state.tetra_groups[index];
    if (g->gssi == 0)
    {
        buf[0] = '\0';
        return 0;
    }
    sniprintf(buf, max_len, "%lu", (unsigned long)g->gssi);
    return 0;
}

static int _ui_getTetraListEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= TETRA_LIST_MAX)
        return -1;

    const tetraGroupList_t *l = &last_state.tetra_lists[index];
    if (l->name[0] != '\0')
        sniprintf(buf, max_len, "%u %s", index + 1, l->name);
    else
        sniprintf(buf, max_len, "%u %s", index + 1,
                  currentLanguage->emptySlot);
    return 0;
}

static int _ui_getTetraListValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= TETRA_LIST_MAX)
        return -1;

    uint8_t n = 0;
    uint16_t mask = last_state.tetra_lists[index].mask;
    for (uint8_t i = 0; i < TETRA_GROUP_MAX; i++)
    {
        if (mask & (1u << i))
            n++;
    }
    sniprintf(buf, max_len, "%u", n);
    return 0;
}

/* Filled by draw before list render */
static uint16_t _ui_list_edit_mask;
static uint8_t  _ui_list_edit_slot;

static int _ui_getTetraListEditEntryName2(char *buf, uint8_t max_len,
                                          uint16_t index)
{
    if (index == 0)
    {
        sniprintf(buf, max_len, "Name");
        return 0;
    }

    uint8_t gi = index - 1;
    if (gi >= TETRA_GROUP_MAX)
        return -1;

    const tetraGroup_t *g = &last_state.tetra_groups[gi];
    bool sel = (_ui_list_edit_mask & (1u << gi)) != 0;

    if (g->gssi == 0)
        sniprintf(buf, max_len, "%s%u %s", sel ? "*" : " ",
                  gi + 1, currentLanguage->emptySlot);
    else if (g->name[0] != '\0')
        sniprintf(buf, max_len, "%s%u %s", sel ? "*" : " ",
                  gi + 1, g->name);
    else
        sniprintf(buf, max_len, "%s%u %lu", sel ? "*" : " ",
                  gi + 1, (unsigned long)g->gssi);
    return 0;
}

static int _ui_getTetraListEditValueName2(char *buf, uint8_t max_len,
                                          uint16_t index)
{
    if (index == 0)
    {
        sniprintf(buf, max_len, "%.12s",
                  last_state.tetra_lists[_ui_list_edit_slot].name);
        return 0;
    }
    buf[0] = '\0';
    return 0;
}

void _ui_drawSettingsTetra(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->tetra);
    if (ui_state->edit_mode && (ui_state->menu_selected == T_ISSI ||
                                ui_state->menu_selected == T_GSSI))
    {
        gfx_print(layout.line3_large_pos, layout.input_font,
                  TEXT_ALIGN_CENTER, color_white, "%lu",
                  (unsigned long)ui_state->new_offset);
    }
    else
    {
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                              _ui_getTetraEntryName, _ui_getTetraValueName);
    }
}

void _ui_drawSettingsTetraGroups(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->groups);
    if (ui_state->edit_mode && ui_state->group_label_edit)
    {
        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "Name %u", ui_state->menu_selected + 1);
        gfx_print(layout.line3_large_pos, layout.input_font,
                  TEXT_ALIGN_CENTER, color_white, "%s",
                  ui_state->new_channel_name);
    }
    else if (ui_state->edit_mode)
    {
        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "GSSI %u", ui_state->menu_selected + 1);
        gfx_print(layout.line3_large_pos, layout.input_font,
                  TEXT_ALIGN_CENTER, color_white, "%lu",
                  (unsigned long)ui_state->new_offset);
    }
    else
    {
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                              _ui_getTetraGroupEntryName,
                              _ui_getTetraGroupValueName);
    }
}

void _ui_drawSettingsTetraLists(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->groupLists);
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getTetraListEntryName,
                          _ui_getTetraListValueName);
}

void _ui_drawSettingsTetraListEdit(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->groupLists);

    _ui_list_edit_slot = ui_state->edit_list_index;
    _ui_list_edit_mask =
        last_state.tetra_lists[ui_state->edit_list_index].mask;

    if (ui_state->edit_mode && ui_state->menu_selected == 0)
    {
        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "Name");
        gfx_print(layout.line3_large_pos, layout.input_font,
                  TEXT_ALIGN_CENTER, color_white, "%s",
                  ui_state->new_list_name);
    }
    else
    {
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                              _ui_getTetraListEditEntryName2,
                              _ui_getTetraListEditValueName2);
    }
}
#endif

#ifdef CONFIG_DMR
static int _ui_getDmrEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    static const char *const names[DMR_S_NUM] =
    {
        "Moni CC", "Moni TG", "Moni TS", "Colour code", "Timeslot",
        "Talkgroup", "RX list", "Contacts", "RX lists", "Rpt timing",
        "TS gate", "Reply hold", "Other TS"
    };

    if (index >= DMR_S_NUM)
        return -1;
    sniprintf(buf, max_len, "%s", names[index]);
    return 0;
}

static int _ui_getDmrValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= DMR_S_NUM)
        return -1;
    switch (index)
    {
        case DMR_S_MONI_CC:
            sniprintf(buf, max_len, "%s",
                      last_state.dmr.moni_cc ? currentLanguage->on
                                             : currentLanguage->off);
            break;
        case DMR_S_MONI_TG:
            sniprintf(buf, max_len, "%s",
                      last_state.dmr.moni_tg ? currentLanguage->on
                                             : currentLanguage->off);
            break;
        case DMR_S_RPT_TIME:
        {
            /* A call through a repeater: its downlink's timing plus this */
            uint8_t v = last_state.dmr.rpt_timing;

            sniprintf(buf, max_len, "%u ms",
                      (unsigned)((v == 0) ? DMR_RPT_TIMING_DEFAULT_MS
                                           : (v - 1) * 5));
            break;
        }
        case DMR_S_TS_GATE:
        {
            /* Off, or the delay from the transmit stream to the air */
            uint8_t v = last_state.dmr.ts_gate;

            if (v >= 1 && v <= DMR_TS_GATE_MAX)
                sniprintf(buf, max_len, "%u ms", (unsigned)(v - 1) * 2u);
            else
                sniprintf(buf, max_len, "%s", currentLanguage->off);
            break;
        }
        case DMR_S_HOLD:
        {
            /* The call heard kept after it, and answered by a PTT */
            uint32_t ms = dmr_hold_ms(last_state.settings.dmrHold);

            if (ms == 0)
                sniprintf(buf, max_len, "%s", currentLanguage->off);
            else
                sniprintf(buf, max_len, "%lu s", (unsigned long)(ms / 1000));
            break;
        }
        case DMR_S_OTHER_TS:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.dmrOtherTsOff ? currentLanguage->off
                                                        : currentLanguage->on);
            break;
        case DMR_S_MONI_TS:
            /* Off: the channel's timeslot only; on: both */
            sniprintf(buf, max_len, "%s",
                      (last_state.settings.dmrSlotFilter == 3)
                          ? currentLanguage->on
                          : currentLanguage->off);
            break;
        case DMR_S_CC:
        case DMR_S_TS:
        case DMR_S_TG:
        case DMR_S_RX_LIST:
        {
            /* The channel in use, memory or VFO; only when it is DMR */
            const channel_t *ch = _ui_focusChannel();
            uint8_t f = (ch->nxdn_96 & 0x80u) ? ch->nxdn_96 : 0x81u;

            if (ch->mode != OPMODE_DMR)
                sniprintf(buf, max_len, "-");
            else if (index == DMR_S_CC)
                sniprintf(buf, max_len, "%u", (unsigned) (f & 15u));
            else if (index == DMR_S_TS)
                sniprintf(buf, max_len, "TS%u",
                          ((f & 0xA0u) == 0xA0u) ? 1u : 2u);
            else if (index == DMR_S_RX_LIST)
            {
                /* None: the channel's talkgroup only (Moni TG off) */
                uint8_t l = ch->nxdn_ran;

                if (l >= 1 && l <= DMR_LIST_MAX &&
                    last_state.dmr.lists[l - 1].name[0] != '\0')
                    sniprintf(buf, max_len, "%u %.10s", (unsigned) l,
                              last_state.dmr.lists[l - 1].name);
                else if (l >= 1 && l <= DMR_LIST_MAX)
                    sniprintf(buf, max_len, "%u", (unsigned) l);
                else
                    sniprintf(buf, max_len, "None");
            }
            else
                sniprintf(buf, max_len, "%s%lu",
                          ((f & 0x90u) == 0x90u) ? "ID" : "TG",
                          (unsigned long) (ch->dpmr_called & DMR_ID_MAX));
            break;
        }
        default:
            buf[0] = '\0';
            break;
    }
    return 0;
}

/* "TG 9 Local", "ID 2080001 Bob" or "-" for an empty slot. */
static void _ui_dmrContactText(char *buf, uint8_t max_len,
                               const dmrEntry_t *c)
{
    if (c->id == 0)
        sniprintf(buf, max_len, "-");
    else
        sniprintf(buf, max_len, "%s%lu %.11s",
                  (c->id & DMR_CONTACT_PRIVATE) ? "ID" : "TG",
                  (unsigned long) (c->id & DMR_ID_MAX), c->name);
}

static int _ui_getDmrContactName(char *buf, uint8_t max_len, uint16_t index)
{
    char text[MAX_ENTRY_LEN];

    if (index >= DMR_CONTACT_MAX)
        return -1;
    _ui_dmrContactText(text, sizeof(text), &last_state.dmr.contacts[index]);
    sniprintf(buf, max_len, "%u %s", index + 1, text);
    return 0;
}

static uint8_t _ui_dmr_slot;

static int _ui_getDmrContactEditName(char *buf, uint8_t max_len,
                                     uint16_t index)
{
    static const char *const names[4] = { "ID", "Type", "Name", "Delete" };

    if (index >= 4)
        return -1;
    sniprintf(buf, max_len, "%s", names[index]);
    return 0;
}

static int _ui_getDmrContactEditValue(char *buf, uint8_t max_len,
                                      uint16_t index)
{
    const dmrEntry_t *c = &last_state.dmr.contacts[_ui_dmr_slot];

    if (index >= 4)
        return -1;
    buf[0] = '\0';
    if (c->id == 0 && index < 3)
    {
        if (index == 0)
            sniprintf(buf, max_len, "-");
        return 0;
    }
    if (index == 0)
        sniprintf(buf, max_len, "%lu", (unsigned long) (c->id & DMR_ID_MAX));
    else if (index == 1)
        sniprintf(buf, max_len, "%s",
                  (c->id & DMR_CONTACT_PRIVATE) ? "Private" : "Group");
    else if (index == 2)
        sniprintf(buf, max_len, "%.11s", c->name);
    return 0;
}

static int _ui_getDmrListName(char *buf, uint8_t max_len, uint16_t index)
{
    const dmrRxList_t *l;

    if (index >= DMR_LIST_MAX)
        return -1;
    l = &last_state.dmr.lists[index];
    if (l->name[0] != '\0')
        sniprintf(buf, max_len, "%u %.11s", index + 1, l->name);
    else
        sniprintf(buf, max_len, "%u %s", index + 1,
                  currentLanguage->emptySlot);
    return 0;
}

static int _ui_getDmrListValue(char *buf, uint8_t max_len, uint16_t index)
{
    uint32_t mask;
    uint8_t n = 0;

    if (index >= DMR_LIST_MAX)
        return -1;
    mask = last_state.dmr.lists[index].mask;
    for (uint8_t i = 0; i < DMR_CONTACT_MAX; i++)
        if (mask & (1ul << i))
            n++;
    sniprintf(buf, max_len, "%u", n);
    return 0;
}

static int _ui_getDmrListEditName(char *buf, uint8_t max_len, uint16_t index)
{
    const dmrRxList_t *l = &last_state.dmr.lists[_ui_dmr_slot];
    char text[MAX_ENTRY_LEN];
    uint8_t ci;

    if (index == 0)
    {
        sniprintf(buf, max_len, "Name");
        return 0;
    }
    if (index == DMR_CONTACT_MAX + 1)
    {
        sniprintf(buf, max_len, "Delete");
        return 0;
    }
    if (index > DMR_CONTACT_MAX + 1)
        return -1;
    ci = index - 1;
    _ui_dmrContactText(text, sizeof(text), &last_state.dmr.contacts[ci]);
    sniprintf(buf, max_len, "%s%s", (l->mask & (1ul << ci)) ? "*" : " ",
              text);
    return 0;
}

static int _ui_getDmrListEditValue(char *buf, uint8_t max_len, uint16_t index)
{
    if (index > DMR_CONTACT_MAX + 1)
        return -1;
    if (index == 0)
        sniprintf(buf, max_len, "%.11s",
                  last_state.dmr.lists[_ui_dmr_slot].name);
    else
        buf[0] = '\0';
    return 0;
}

static void _ui_dmrTitle(const char *title)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "%s", title);
}

static void _ui_dmrInput(const char *label, const char *text)
{
    gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "%s", label);
    gfx_print(layout.line3_large_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "%s", text);
}

static void _ui_dmrNumber(const char *label, uint32_t v)
{
    char text[12];

    sniprintf(text, sizeof(text), "%lu", (unsigned long) v);
    _ui_dmrInput(label, text);
}

#ifdef CONFIG_P25_RX
static int _ui_getP25EntryName(char *buf, uint8_t max_len, uint16_t index)
{
    static const char *const names[P25_S_NUM] =
    {
        "Follow calls", "Encrypted", "Talkgroups", "NAC", "Talkgroup"
    };

    if (index >= P25_S_NUM)
        return -1;
    sniprintf(buf, max_len, "%s", names[index]);
    return 0;
}

static int _ui_getP25ValueName(char *buf, uint8_t max_len, uint16_t index)
{
    switch (index)
    {
        case 0:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.p25NoFollow ? currentLanguage->off
                                                      : currentLanguage->on);
            break;
        case 1:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.p25HideEnc ? "Hide" : "Show");
            break;
        case 2:
            sniprintf(buf, max_len, "%s",
                      last_state.settings.p25Listed ? "Listed" : "All");
            break;
        case P25_S_NAC:
        case P25_S_TG:
        {
            /* The channel in use, memory or VFO; only when it is P25 */
            const channel_t *ch = _ui_focusChannel();
            uint32_t nac = (ch->nxdn_src <= 0xFFFu) ? ch->nxdn_src : 0;

            if (ch->mode != OPMODE_P25)
                sniprintf(buf, max_len, "-");
            else if (index == P25_S_TG)
                sniprintf(buf, max_len, "%u",
                          (unsigned) (ch->dpmr_called & 0xFFFFu));
            else if (nac == 0)
                sniprintf(buf, max_len, "Any (TX 293)");
            else
                sniprintf(buf, max_len, "%03X", (unsigned) nac);
            break;
        }
        default:
            return -1;
    }
    return 0;
}

void _ui_drawSettingsP25(ui_state_t *ui_state)
{
    _ui_dmrTitle("P25");
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getP25EntryName, _ui_getP25ValueName);
}
#endif

void _ui_drawSettingsDmr(ui_state_t *ui_state)
{
    _ui_dmrTitle("DMR");
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getDmrEntryName, _ui_getDmrValueName);
}

void _ui_drawSettingsDmrContacts(ui_state_t *ui_state)
{
    _ui_dmrTitle("Contacts");
    _ui_drawMenuList(ui_state->menu_selected, _ui_getDmrContactName);
}

void _ui_drawSettingsDmrContactEdit(ui_state_t *ui_state)
{
    char title[16];

    _ui_dmr_slot = ui_state->edit_list_index;
    sniprintf(title, sizeof(title), "Contact %u", _ui_dmr_slot + 1);
    _ui_dmrTitle(title);
    if (ui_state->edit_mode && ui_state->menu_selected == 0)
        _ui_dmrNumber("ID", ui_state->new_offset);
    else if (ui_state->edit_mode && ui_state->menu_selected == 2)
        _ui_dmrInput("Name", ui_state->new_channel_name);
    else
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                              _ui_getDmrContactEditName,
                              _ui_getDmrContactEditValue);
}

void _ui_drawSettingsDmrLists(ui_state_t *ui_state)
{
    _ui_dmrTitle("RX lists");
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getDmrListName, _ui_getDmrListValue);
}

void _ui_drawSettingsDmrListEdit(ui_state_t *ui_state)
{
    _ui_dmr_slot = ui_state->edit_list_index;
    _ui_dmrTitle("RX list");
    if (ui_state->edit_mode && ui_state->menu_selected == 0)
        _ui_dmrInput("Name", ui_state->new_list_name);
    else
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                              _ui_getDmrListEditName,
                              _ui_getDmrListEditValue);
}
#endif

void _ui_drawChannelDelete(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->deleteChannel);
    gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "CH %03d", ui_state->save_channel_index + 1);
    gfx_print(layout.line3_pos, layout.line1_font, TEXT_ALIGN_CENTER,
              color_white, "%s", currentLanguage->confirmDelete);
}

#ifdef CONFIG_IDENTITIES
/* Modes whose own address comes from the identity (not M17, TETRA). */
static bool _ui_ceUsesIdentity(uint8_t mode)
{
    switch (mode)
    {
#ifdef CONFIG_M17
        case OPMODE_M17:
#endif
#ifdef CONFIG_DSTAR
        case OPMODE_DSTAR:
#endif
#ifdef CONFIG_NXDN
        case OPMODE_NXDN:
#endif
#ifdef CONFIG_DPMR
        case OPMODE_DPMR:
#endif
#ifdef CONFIG_YSF
        case OPMODE_YSF:
#endif
#ifdef CONFIG_DMR
        case OPMODE_DMR:
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
#endif
#ifdef CONFIG_DVAUTO
        case OPMODE_AUTO:
#endif
            return true;
        default:
            return false;
    }
}
#endif

/**
 * Map a visible row index to a channel-edit field id for the working channel.
 */
static uint8_t _ui_ceFields(const channel_t *ch, uint8_t *fields)
{
    uint8_t n = 0;

    fields[n++] = CE_LABEL;
#ifdef UI_OWN_BANKS
    /* A roaming channel takes its frequency from its bank. */
    if (!roam_chan_is(ch))
#endif
    {
        fields[n++] = CE_RX_FREQ;
        fields[n++] = CE_TX_FREQ;
    }
    fields[n++] = CE_MODE;
#ifdef UI_OWN_BANKS
    if (roam_chan_mode(ch->mode))
        fields[n++] = CE_ROAM;
#endif
    /* TX power, every mode: the levels of the quick menu (key 6). */
    fields[n++] = CE_POWER;
    if (ch->mode == OPMODE_FM)
    {
        /* The kind of tone, then its value once there is one */
        fields[n++] = CE_FM_RX_TYPE;
        if (fm_tone_type(&ch->fm, false) != FM_TONE_OFF)
            fields[n++] = CE_FM_RX_TONE;
        fields[n++] = CE_FM_TX_TYPE;
        if (fm_tone_type(&ch->fm, true) != FM_TONE_OFF)
            fields[n++] = CE_FM_TX_TONE;
        fields[n++] = CE_FM_BW;
    }
#ifdef CONFIG_M17
    else if (ch->mode == OPMODE_M17)
    {
        fields[n++] = CE_M17_CAN;
        fields[n++] = CE_M17_DEST;
    }
#endif
#ifdef CONFIG_TETRA
    else if (ch->mode == OPMODE_TETRA)
    {
        fields[n++] = CE_TETRA_LIST;
        fields[n++] = CE_TETRA_GSSI;
    }
#endif
#ifdef CONFIG_NXDN
    else if (ch->mode == OPMODE_NXDN)
    {
        fields[n++] = CE_NXDN_BW;
        fields[n++] = CE_NXDN_RAN;
        /* The source is the identity's, below. */
        fields[n++] = CE_NXDN_DST;
    }
#endif
#ifdef CONFIG_DSTAR
    else if (ch->mode == OPMODE_DSTAR)
    {
        fields[n++] = CE_DSTAR_UR;
        fields[n++] = CE_DSTAR_RPT1;
        fields[n++] = CE_DSTAR_RPT2;
    }
#endif
#ifdef CONFIG_YSF
    else if (ch->mode == OPMODE_YSF)
    {
        fields[n++] = CE_YSF_RX;
        fields[n++] = CE_YSF_TX;
        fields[n++] = CE_YSF_DEST;
        fields[n++] = CE_YSF_DEV;
        fields[n++] = CE_YSF_DT;
    }
#endif
#ifdef CONFIG_DPMR
    else if (ch->mode == OPMODE_DPMR)
    {
        /* The own ID is the identity's, below. */
        fields[n++] = CE_DPMR_CALLED;
    }
#endif
#ifdef CONFIG_DMR
    /* DMR keeps its IDs in the dPMR fields, 24 bits as well. */
    else if (ch->mode == OPMODE_DMR)
    {
        /* The own ID is the radio's, in Settings > Digital > DMR. */
        fields[n++] = CE_DMR_TG;
        fields[n++] = CE_DMR_CALL;
        fields[n++] = CE_DMR_CC;
        fields[n++] = CE_DMR_TS;
        fields[n++] = CE_DMR_LIST;
    }
#endif
#ifdef CONFIG_P25_RX
    /* P25 keeps its NAC in the NXDN source, its talkgroup in dPMR's. */
    else if (ch->mode == OPMODE_P25)
    {
        fields[n++] = CE_P25_NAC;
        fields[n++] = CE_DPMR_CALLED;
    }
#endif
#ifdef CONFIG_IDENTITIES
    /* Digital modes that send an own address: the identity to use. */
    if (_ui_ceUsesIdentity(ch->mode))
        fields[n++] = CE_IDENTITY;
#endif
#ifdef UI_OWN_BANKS
    fields[n++] = CE_BANKS;
    /* The scan has no use for a roaming channel. */
    if (!roam_chan_is(ch))
        fields[n++] = CE_SKIP;
#endif
    fields[n++] = CE_SAVE;
    return n;
}

static uint8_t _ui_ceFieldAt(const channel_t *ch, uint8_t index)
{
    uint8_t fields[CE_NUM];
    uint8_t n = _ui_ceFields(ch, fields);

    if (index >= n)
        return CE_SAVE;
    return fields[index];
}

/* Counted from the field list, so the two cannot disagree. */
uint8_t _ui_channelEditFieldCount(const channel_t *ch)
{
    uint8_t fields[CE_NUM];

    return _ui_ceFields(ch, fields);
}

uint8_t _ui_channelEditFieldId(const channel_t *ch, uint8_t index)
{
    return _ui_ceFieldAt(ch, index);
}

/* Row of a field in the list of the channel's mode, the first if absent. */
uint8_t _ui_channelEditFieldRow(const channel_t *ch, uint8_t field)
{
    uint8_t fields[CE_NUM];
    uint8_t n = _ui_ceFields(ch, fields);

    for (uint8_t i = 0; i < n; i++)
    {
        if (fields[i] == field)
            return i;
    }
    return 0;
}

/* Set by draw before listing */
static channel_t _ui_ce_ch;

static int _ui_getCeEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= _ui_channelEditFieldCount(&_ui_ce_ch))
        return -1;

    switch (_ui_ceFieldAt(&_ui_ce_ch, index))
    {
        case CE_LABEL:
            sniprintf(buf, max_len, "%s", currentLanguage->editChannel);
            break;
        case CE_RX_FREQ:
            sniprintf(buf, max_len, "%s", currentLanguage->rxFrequency);
            break;
        case CE_TX_FREQ:
            sniprintf(buf, max_len, "%s", currentLanguage->txFrequency);
            break;
        case CE_MODE:
            sniprintf(buf, max_len, "%s", currentLanguage->mode);
            break;
        case CE_FM_RX_TYPE:
            sniprintf(buf, max_len, "RX Tone");
            break;
        case CE_FM_RX_TONE:
            sniprintf(buf, max_len, "RX Value");
            break;
        case CE_FM_TX_TYPE:
            sniprintf(buf, max_len, "TX Tone");
            break;
        case CE_FM_TX_TONE:
            sniprintf(buf, max_len, "TX Value");
            break;
        case CE_M17_CAN:
            sniprintf(buf, max_len, "%s", currentLanguage->CAN);
            break;
        case CE_M17_DEST:
            sniprintf(buf, max_len, "%s", currentLanguage->module);
            break;
        case CE_TETRA_LIST:
            sniprintf(buf, max_len, "%s", currentLanguage->activeList);
            break;
        case CE_TETRA_GSSI:
            sniprintf(buf, max_len, "GSSI");
            break;
        case CE_ROAM:
            sniprintf(buf, max_len, "Roaming");
            break;
        case CE_NXDN_RAN:
            sniprintf(buf, max_len, "%s", currentLanguage->ran);
            break;
        case CE_NXDN_SRC:
            sniprintf(buf, max_len, "Src");
            break;
        case CE_NXDN_DST:
            sniprintf(buf, max_len, "Dst");
            break;
        case CE_DSTAR_UR:
            sniprintf(buf, max_len, "UR");
            break;
        case CE_DSTAR_RPT1:
            sniprintf(buf, max_len, "RPT1");
            break;
        case CE_DSTAR_RPT2:
            sniprintf(buf, max_len, "RPT2");
            break;
        case CE_YSF_RX:
            sniprintf(buf, max_len, "DG RX");
            break;
        case CE_YSF_TX:
            sniprintf(buf, max_len, "DG TX");
            break;
        case CE_YSF_DEST:
            sniprintf(buf, max_len, "Dest");
            break;
        case CE_YSF_DEV:
            sniprintf(buf, max_len, "Dev");
            break;
        case CE_YSF_DT:
            sniprintf(buf, max_len, "DT");
            break;
        case CE_DPMR_OWN:
            sniprintf(buf, max_len, "%s",
                      _ui_ce_ch.mode == OPMODE_DMR ? "My ID" : "Own");
            break;
        case CE_DPMR_CALLED:
            sniprintf(buf, max_len, "%s",
                      _ui_ce_ch.mode == OPMODE_DMR   ? "TG/ID" :
                      _ui_ce_ch.mode == OPMODE_P25 ? "TG" : "Called");
            break;
        case CE_DMR_CC:
            sniprintf(buf, max_len, "CC");
            break;
        case CE_DMR_CALL:
            sniprintf(buf, max_len, "Call");
            break;
        case CE_DMR_TS:
            sniprintf(buf, max_len, "TS");
            break;
        case CE_DMR_TG:
            sniprintf(buf, max_len, "TG/ID");
            break;
        case CE_DMR_LIST:
            sniprintf(buf, max_len, "RX list");
            break;
        case CE_P25_NAC:
            sniprintf(buf, max_len, "NAC");
            break;
        case CE_NXDN_BW:
            sniprintf(buf, max_len, "BW");
            break;
        case CE_FM_BW:
            sniprintf(buf, max_len, "%s", currentLanguage->bandwidth);
            break;
        case CE_IDENTITY:
            sniprintf(buf, max_len, "Identity");
            break;
        case CE_POWER:
            sniprintf(buf, max_len, "Power");
            break;
        case CE_BANKS:
            sniprintf(buf, max_len, "Banks");
            break;
        case CE_SKIP:
            sniprintf(buf, max_len, "Skip scan");
            break;
        case CE_SAVE:
            sniprintf(buf, max_len, "%s", currentLanguage->save);
            break;
        default:
            return -1;
    }
    return 0;
}

/*
 * The identity a channel sends with: its label, "(default)" at 0 for
 * whichever identity is the default at the time.
 */
static void _ui_identityText(char *buf, size_t len, const channel_t *ch)
{
    if (ch->identity >= 1 && ch->identity <= IDENTITY_MAX &&
        last_state.identities.ids[ch->identity - 1].used)
        identity_label(&last_state.identities.ids[ch->identity - 1],
                       buf, len);
    else
        sniprintf(buf, len, "(default)");
}

static int _ui_getCeValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= _ui_channelEditFieldCount(&_ui_ce_ch))
        return -1;

    const channel_t *ch = &_ui_ce_ch;
    switch (_ui_ceFieldAt(ch, index))
    {
        case CE_LABEL:
            sniprintf(buf, max_len, "%.12s",
                      ch->name[0] ? ch->name : "-");
            break;
        case CE_RX_FREQ:
            sniprintf(buf, max_len, "%lu.%03lu",
                      (unsigned long)(ch->rx_frequency / 1000000lu),
                      (unsigned long)((ch->rx_frequency % 1000000lu) / 1000));
            break;
        case CE_TX_FREQ:
            sniprintf(buf, max_len, "%lu.%03lu",
                      (unsigned long)(ch->tx_frequency / 1000000lu),
                      (unsigned long)((ch->tx_frequency % 1000000lu) / 1000));
            break;
        case CE_MODE:
            if (ch->mode == OPMODE_FM)
                sniprintf(buf, max_len, "FM");
            else if (ch->mode == OPMODE_AM)
                sniprintf(buf, max_len, "%s", currentLanguage->am);
            else if (ch->mode == OPMODE_USB)
                sniprintf(buf, max_len, "%s", currentLanguage->usb);
            else if (ch->mode == OPMODE_LSB)
                sniprintf(buf, max_len, "%s", currentLanguage->lsb);
#ifdef CONFIG_M17
            else if (ch->mode == OPMODE_M17)
                sniprintf(buf, max_len, "M17");
#endif
#ifdef CONFIG_TETRA
            else if (ch->mode == OPMODE_TETRA)
                sniprintf(buf, max_len, "TETRA");
#endif
#ifdef CONFIG_DVAUTO
            else if (ch->mode == OPMODE_AUTO)
                sniprintf(buf, max_len, "Auto");
#endif
#ifdef CONFIG_DSTAR
            else if (ch->mode == OPMODE_DSTAR)
                sniprintf(buf, max_len, "%s", currentLanguage->dstar);
#endif
#ifdef CONFIG_NXDN
            else if (ch->mode == OPMODE_NXDN)
                sniprintf(buf, max_len, "%s", currentLanguage->nxdn);
#endif
#ifdef CONFIG_DPMR
            else if (ch->mode == OPMODE_DPMR)
                sniprintf(buf, max_len, "%s", currentLanguage->dpmr);
#endif
#ifdef CONFIG_YSF
            else if (ch->mode == OPMODE_YSF)
                sniprintf(buf, max_len, "%s", currentLanguage->ysf);
#endif
#ifdef CONFIG_DMR
            else if (ch->mode == OPMODE_DMR)
                sniprintf(buf, max_len, "DMR");
#endif
#ifdef CONFIG_P25_RX
            else if (ch->mode == OPMODE_P25)
                sniprintf(buf, max_len, "P25");
#endif
            else
                sniprintf(buf, max_len, "?");
            break;
        case CE_FM_RX_TYPE:
        case CE_FM_TX_TYPE:
            sniprintf(buf, max_len, "%s",
                      _ui_toneTypeName(&ch->fm, _ui_ceFieldAt(ch, index) ==
                                                    CE_FM_TX_TYPE));
            break;
        case CE_FM_RX_TONE:
        case CE_FM_TX_TONE:
            fm_tone_text(buf, max_len, &ch->fm,
                         _ui_ceFieldAt(ch, index) == CE_FM_TX_TONE);
            break;
        case CE_M17_CAN:
            sniprintf(buf, max_len, "%u", ch->m17.txCan);
            break;
        case CE_M17_DEST:
        {
            char mod = channel_m17_module(ch);

            if (mod != '\0')
                sniprintf(buf, max_len, "%c", mod);
            else
                sniprintf(buf, max_len, "#All");
            break;
        }
        case CE_ROAM:
        {
            uint8_t slot = roam_chan_slot(ch);

            if (slot >= SCAN_BANK_MAX)
                sniprintf(buf, max_len, "%s", currentLanguage->off);
            else if (!last_state.scan_banks.b[slot].used)
                sniprintf(buf, max_len, "No bank");
            else
                scan_bank_label(&last_state.scan_banks.b[slot], buf, max_len);
            break;
        }
        case CE_TETRA_GSSI:
        {
            unsigned long gssi = (unsigned long)chan_dst_tetraGssi(ch);

            if (gssi == 0)
                sniprintf(buf, max_len, "%s", currentLanguage->off);
            else
                sniprintf(buf, max_len, "%lu", gssi);
            break;
        }
        case CE_TETRA_LIST:
#ifdef CONFIG_TETRA
            if (chan_dst_tetraGssi(ch) != 0)
                sniprintf(buf, max_len, "GSSI only");
            else if (ch->tetra.listen_all || ch->tetra.list_index == 0)
                sniprintf(buf, max_len, "%s", currentLanguage->listenAll);
            else if (ch->tetra.list_index <= TETRA_LIST_MAX &&
                     last_state.tetra_lists[ch->tetra.list_index - 1].name[0])
                sniprintf(buf, max_len, "%.10s",
                          last_state.tetra_lists[ch->tetra.list_index - 1].name);
            else
                sniprintf(buf, max_len, "%u", ch->tetra.list_index);
#else
            buf[0] = '\0';
#endif
            break;
        case CE_NXDN_RAN:
            sniprintf(buf, max_len, "%u", ch->nxdn_ran);
            break;
        case CE_NXDN_SRC:
            /* Not shown any more: the identity's is sent. */
            sniprintf(buf, max_len, "%u", ch->nxdn_src);
            break;
        case CE_NXDN_DST:
            sniprintf(buf, max_len, "%u", ch->nxdn_dst);
            break;
        case CE_DSTAR_UR:
            sniprintf(buf, max_len, "%.8s", ch->dstar_ur);
            break;
        case CE_DSTAR_RPT1:
            sniprintf(buf, max_len, "%.8s", ch->dstar_rpt1);
            break;
        case CE_DSTAR_RPT2:
            sniprintf(buf, max_len, "%.8s", ch->dstar_rpt2);
            break;
        case CE_YSF_RX:
            sniprintf(buf, max_len, "%u", ch->ysf_rx_dgid);
            break;
        case CE_YSF_TX:
            sniprintf(buf, max_len, "%u", ch->ysf_tx_dgid);
            break;
        case CE_YSF_DEST:
            sniprintf(buf, max_len, "%.10s", ch->ysf_dest);
            break;
        case CE_YSF_DEV:
            sniprintf(buf, max_len, "%s", ch->ysf_narrow ? "N" : "W");
            break;
        case CE_YSF_DT:
        {
            static const char *dt[] = { "V/D1", "DN", "DN", "VW" };
            sniprintf(buf, max_len, "%s", dt[ysf_dt_usable(ch->ysf_dt)]);
            break;
        }
        case CE_DPMR_OWN:
            /* Not shown any more: the identity's is sent. */
            sniprintf(buf, max_len, "%lu", (unsigned long) ch->dpmr_own);
            break;
        case CE_DPMR_CALLED:
            /* P25 sends the talkgroup's 16 bits */
            sniprintf(buf, max_len, "%lu",
                      (unsigned long) ((ch->mode == OPMODE_P25)
                                           ? (ch->dpmr_called & 0xFFFFu)
                                           : ch->dpmr_called));
            break;
        case CE_P25_NAC:
            /* 0 is the default NAC, $293 */
            sniprintf(buf, max_len, "%03X",
                      ch->nxdn_src ? (unsigned) (ch->nxdn_src & 0xFFFu)
                                   : 0x293u);
            break;
        case CE_DMR_CC:
            sniprintf(buf, max_len, "%u",
                      (ch->nxdn_96 & 0x80u) ? (unsigned) (ch->nxdn_96 & 15u)
                                            : 1u);
            break;
        case CE_DMR_CALL:
            sniprintf(buf, max_len, "%s",
                      ((ch->nxdn_96 & 0x90u) == 0x90u) ? "Private"
                                                       : "Group");
            break;
        case CE_DMR_TS:
            sniprintf(buf, max_len, "%u", (((ch->nxdn_96 & 0xA0u) == 0xA0u) ? 1u : 2u));
            break;
        case CE_NXDN_BW:
            sniprintf(buf, max_len, "%s",
                      (ch->nxdn_96 & 0x40u) ? "12.5" : "6.25");
            break;
        case CE_FM_BW:
            sniprintf(buf, max_len, "%s",
                      _ui_bandwidthName(ch->bandwidth));
            break;
        case CE_DMR_TG:
        {
            bool priv = (ch->nxdn_96 & 0x90u) == 0x90u;
            const char *name = dmr_contact_name(last_state.dmr.contacts,
                                                ch->dpmr_called & DMR_ID_MAX,
                                                priv);

            if (name != NULL)
                sniprintf(buf, max_len, "%.11s", name);
            else
                sniprintf(buf, max_len, "%lu",
                          (unsigned long) ch->dpmr_called);
            break;
        }
        case CE_DMR_LIST:
            if (ch->nxdn_ran == 0 || ch->nxdn_ran > DMR_LIST_MAX)
                sniprintf(buf, max_len, "None");
            else if (last_state.dmr.lists[ch->nxdn_ran - 1].name[0] != '\0')
                sniprintf(buf, max_len, "%.11s",
                          last_state.dmr.lists[ch->nxdn_ran - 1].name);
            else
                sniprintf(buf, max_len, "List %u", ch->nxdn_ran);
            break;
        case CE_IDENTITY:
            _ui_identityText(buf, max_len, ch);
            break;
        case CE_POWER:
            if (ch->power % 1000 == 0)
                sniprintf(buf, max_len, "%luW",
                          (unsigned long)(ch->power / 1000));
            else
                sniprintf(buf, max_len, "%lu.%luW",
                          (unsigned long)(ch->power / 1000),
                          (unsigned long)((ch->power % 1000) / 100));
            break;
        case CE_BANKS:
            ui_bankMaskText(ui_bnk.ce_mask, buf, max_len);
            break;
        case CE_SKIP:
            sniprintf(buf, max_len, "%s", ui_bnk.ce_skip ? "Yes" : "No");
            break;
        case CE_SAVE:
            buf[0] = '\0';
            break;
        default:
            return -1;
    }
    return 0;
}

void _ui_drawChannelEdit(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "CH %03d", ui_state->save_channel_index + 1);
    _ui_ce_ch = ui_state->edit_channel;

    if (ui_state->edit_mode &&
        (_ui_ceFieldAt(&_ui_ce_ch, ui_state->menu_selected) == CE_RX_FREQ ||
         _ui_ceFieldAt(&_ui_ce_ch, ui_state->menu_selected) == CE_TX_FREQ))
    {
        uint8_t f = _ui_ceFieldAt(&_ui_ce_ch, ui_state->menu_selected);

        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "%s",
                  f == CE_RX_FREQ ? currentLanguage->rxFrequency
                                  : currentLanguage->txFrequency);
        gfx_print(layout.line3_large_pos, layout.input_font,
                  TEXT_ALIGN_CENTER, color_white, "%lu.%06lu",
                  (unsigned long)(ui_state->new_rx_frequency / 1000000lu),
                  (unsigned long)(ui_state->new_rx_frequency % 1000000lu));
    }
    else if (ui_state->edit_mode &&
        _ui_ceFieldAt(&_ui_ce_ch, ui_state->menu_selected) == CE_LABEL)
    {
        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "%s", currentLanguage->editChannel);
        gfx_print(layout.line3_large_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "%s", ui_state->new_channel_name);
    }
    else if (ui_state->edit_mode)
    {
        uint8_t f = _ui_ceFieldAt(&_ui_ce_ch, ui_state->menu_selected);
        char title[24];

        if (f == CE_DSTAR_UR || f == CE_DSTAR_RPT1 ||
            f == CE_DSTAR_RPT2 || f == CE_YSF_DEST ||
            f == CE_DPMR_OWN || f == CE_P25_NAC)
        {
            title[0] = '\0';
            _ui_getCeEntryName(title, sizeof(title), ui_state->menu_selected);
            gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                      color_white, "%s", title);
            gfx_print(layout.line3_large_pos, layout.input_font,
                      TEXT_ALIGN_CENTER, color_white, "%s",
                      ui_state->new_callsign);
        }
        else
        {
            _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                                  _ui_getCeEntryName, _ui_getCeValueName);
        }
    }
    else
    {
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                              _ui_getCeEntryName, _ui_getCeValueName);
    }
}

#ifdef CONFIG_TETRA
void _ui_drawSettingsTetraListDelete(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->deleteList);
    gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
              color_white, "%u %s", ui_state->edit_list_index + 1,
              last_state.tetra_lists[ui_state->edit_list_index].name[0]
                  ? last_state.tetra_lists[ui_state->edit_list_index].name
                  : currentLanguage->emptySlot);
    gfx_print(layout.line3_pos, layout.line1_font, TEXT_ALIGN_CENTER,
              color_white, "%s", currentLanguage->confirmDelete);
}
#endif

int _ui_dvMenuCount(void)
{
    return 1
#ifdef CONFIG_M17
        + 1
#endif
#ifdef CONFIG_DSTAR
        + 1
#endif
#ifdef CONFIG_NXDN
        + 1
#endif
#ifdef CONFIG_DPMR
        + 1
#endif
#ifdef CONFIG_DMR
        + 1
#endif
#ifdef CONFIG_P25_RX
        + 1
#endif
#ifdef CONFIG_YSF
        + 1
#endif
#if defined(CONFIG_TETRA) || defined(CONFIG_TETRA_AFC)
        + 1
#endif
        ;
}

int _ui_dvMenuKind(uint8_t index)
{
    uint8_t n = 0;

    if (index == n++)
        return DV_KIND_CALL;
#ifdef CONFIG_M17
    if (index == n++)
        return DV_KIND_M17;
#endif
#ifdef CONFIG_DSTAR
    if (index == n++)
        return DV_KIND_DSTAR;
#endif
#ifdef CONFIG_NXDN
    if (index == n++)
        return DV_KIND_NXDN;
#endif
#ifdef CONFIG_DPMR
    if (index == n++)
        return DV_KIND_DPMR;
#endif
#ifdef CONFIG_DMR
    if (index == n++)
        return DV_KIND_DMR;
#endif
#ifdef CONFIG_P25_RX
    if (index == n++)
        return DV_KIND_P25;
#endif
#ifdef CONFIG_YSF
    if (index == n++)
        return DV_KIND_YSF;
#endif
#if defined(CONFIG_TETRA) || defined(CONFIG_TETRA_AFC)
    if (index == n++)
        return DV_KIND_TETRA;
#endif
    (void) n;
    return DV_KIND_CALL;
}

int _ui_dvMenuIndex(int kind)
{
    uint8_t i;

    for (i = 0; i < (uint8_t) _ui_dvMenuCount(); i++)
    {
        if (_ui_dvMenuKind(i) == kind)
            return (int) i;
    }
    return 0;
}

int _ui_getDvEntryName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= (uint8_t) _ui_dvMenuCount())
        return -1;
    switch (_ui_dvMenuKind(index))
    {
        case DV_KIND_CALL:
#ifdef CONFIG_IDENTITIES
            sniprintf(buf, max_len, "Identities");
#else
            sniprintf(buf, max_len, "%s", currentLanguage->callsign);
#endif
            break;
        case DV_KIND_M17:
            sniprintf(buf, max_len, "M17");
            break;
        case DV_KIND_DSTAR:
            sniprintf(buf, max_len, "%s", currentLanguage->dstar);
            break;
        case DV_KIND_NXDN:
            sniprintf(buf, max_len, "%s", currentLanguage->nxdn);
            break;
        case DV_KIND_DPMR:
            sniprintf(buf, max_len, "%s", currentLanguage->dpmr);
            break;
        case DV_KIND_YSF:
            sniprintf(buf, max_len, "%s", currentLanguage->ysf);
            break;
        case DV_KIND_TETRA:
            sniprintf(buf, max_len, "TETRA");
            break;
        case DV_KIND_DMR:
            sniprintf(buf, max_len, "DMR");
            break;
        case DV_KIND_P25:
            sniprintf(buf, max_len, "P25");
            break;
        default:
            buf[0] = '\0';
            break;
    }
    return 0;
}

int _ui_getDvValueName(char *buf, uint8_t max_len, uint16_t index)
{
    if (index >= (uint8_t) _ui_dvMenuCount())
        return -1;
    if (_ui_dvMenuKind(index) == DV_KIND_CALL)
    {
#ifdef CONFIG_IDENTITIES
        /* The default identity's callsign, sent by the VFOs. */
        identity_t id;
        size_t     n = 0;

        identity_resolve(&last_state.identities, 0, &id);
        while (n < IDENTITY_CALL_LEN && n + 1 < max_len &&
               id.callsign[n] != '\0' && id.callsign[n] != ' ')
        {
            buf[n] = id.callsign[n];
            n++;
        }
        buf[n] = '\0';
        if (n == 0)
#endif
            sniprintf(buf, max_len, "%.9s", state.settings.callsign);
    }
    else
        buf[0] = '\0';
    return 0;
}

static uint8_t dv_shown_page;

/*
 * Rows of a Digital page. The own IDs (NXDN identity row 1, dPMR
 * identity row 0) are not shown: they are the identity's, the default
 * one on a VFO and the channel's in the channel editor. Rows keep their
 * numbers inside; these map the rows shown to them and back.
 */
uint8_t _ui_dvRowMap(uint8_t page, uint8_t shown)
{
    if (page == 2)
        return (shown == 0) ? 0 : 2;
    if (page == 3)
        return 1;
    return shown;
}

uint8_t _ui_dvRowUnmap(uint8_t page, uint8_t row)
{
    if (page == 2)
        return (row == 0) ? 0 : 1;
    if (page == 3)
        return 0;
    return row;
}

int _ui_dvPageRows(uint8_t page)
{
    if (page == 1)
        return 3;
    if (page == 2)
        return 2;
    if (page == 3)
        return 1;
    if (page == 4)
        return 5;
    return 1;
}

static int dv_page_rows(uint8_t page)
{
    return _ui_dvPageRows(page);
}

int _ui_getDvPageName(char *buf, uint8_t max_len, uint16_t index)
{
    static const char *dstar[] = { "UR", "RPT1", "RPT2" };
    /* The own ID is the identity's: the row picks the identity. */
    static const char *nxdn[] = { "RAN", "Identity", "Dst" };
    static const char *dpmr[] = { "Identity", "Called" };
    static const char *ysf[] = { "DG RX", "DG TX", "Dest", "Dev", "DT" };
    const char *const *names = dstar;

    if (index >= dv_page_rows(dv_shown_page))
        return -1;
    index = _ui_dvRowMap(dv_shown_page, index);
    if (dv_shown_page == 2)
        names = nxdn;
    else if (dv_shown_page == 3)
        names = dpmr;
    else if (dv_shown_page == 4)
        names = ysf;
    sniprintf(buf, max_len, "%s", names[index]);
    return 0;
}

int _ui_getDvPageValue(char *buf, uint8_t max_len, uint16_t index)
{
    static const char *dt[] = { "V/D1", "DN", "DN", "VW" };

    if (index >= dv_page_rows(dv_shown_page))
        return -1;
    index = _ui_dvRowMap(dv_shown_page, index);
    const channel_t *ch = _ui_focusChannel();

    if (dv_shown_page == 1) {
        const char *s = ch->dstar_ur;
        if (index == 1)
            s = ch->dstar_rpt1;
        else if (index == 2)
            s = ch->dstar_rpt2;
        sniprintf(buf, max_len, "%.8s", s);
        return 0;
    }
    if (dv_shown_page == 2) {
        if (index == 0)
            sniprintf(buf, max_len, "%u", ch->nxdn_ran);
        else if (index == 1)
            _ui_identityText(buf, max_len, ch);
        else
            sniprintf(buf, max_len, "%u", ch->nxdn_dst);
        return 0;
    }
    if (dv_shown_page == 3) {
        if (index)
            sniprintf(buf, max_len, "%lu", (unsigned long) ch->dpmr_called);
        else
            _ui_identityText(buf, max_len, ch);
        return 0;
    }
    if (index == 0)
        sniprintf(buf, max_len, "%u", ch->ysf_rx_dgid);
    else if (index == 1)
        sniprintf(buf, max_len, "%u", ch->ysf_tx_dgid);
    else if (index == 2)
        sniprintf(buf, max_len, "%.10s", ch->ysf_dest);
    else if (index == 3)
        sniprintf(buf, max_len, "%s", ch->ysf_narrow ? "N" : "W");
    else
        sniprintf(buf, max_len, "%s", dt[ysf_dt_usable(ch->ysf_dt)]);
    return 0;
}

void _ui_drawSettingsDigital(ui_state_t *ui_state)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, currentLanguage->digital);
    if (ui_state->edit_mode)
    {
        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "%s", currentLanguage->callsign);
        gfx_print(layout.line3_large_pos, layout.input_font,
                  TEXT_ALIGN_CENTER, color_white, "%s",
                  ui_state->new_callsign);
        return;
    }
    _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                          _ui_getDvEntryName, _ui_getDvValueName);
}

void _ui_drawSettingsDvPage(ui_state_t *ui_state)
{
    const char *title = "Digital";

    dv_shown_page = ui_state->dv_page;
    if (dv_shown_page == 1)
        title = currentLanguage->dstar;
    else if (dv_shown_page == 2)
        title = currentLanguage->nxdn;
    else if (dv_shown_page == 3)
        title = currentLanguage->dpmr;
    else if (dv_shown_page == 4)
        title = currentLanguage->ysf;
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, title);
    if (ui_state->edit_mode &&
        (dv_shown_page == 1 ||
         (dv_shown_page == 3 && ui_state->menu_selected == 1) ||
         (dv_shown_page == 4 && ui_state->menu_selected == 2)))
    {
        char name[16];

        name[0] = '\0';
        _ui_getDvPageName(name, sizeof(name),
                          _ui_dvRowUnmap(dv_shown_page,
                                         ui_state->menu_selected));
        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, "%s", name);
        gfx_print(layout.line3_large_pos, layout.input_font,
                  TEXT_ALIGN_CENTER, color_white, "%s",
                  ui_state->new_callsign);
        return;
    }
    {
        /* The list counts the rows shown: draw with that index. */
        uint8_t row = ui_state->menu_selected;

        ui_state->menu_selected = _ui_dvRowUnmap(dv_shown_page, row);
        _ui_drawMenuListValue(ui_state, ui_state->menu_selected,
                              _ui_getDvPageName, _ui_getDvPageValue);
        ui_state->menu_selected = row;
    }
}
