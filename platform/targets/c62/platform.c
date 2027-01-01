/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <interfaces/platform.h>
#include <interfaces/delays.h>
#include <interfaces/nvmem.h>
#include <hwconfig.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>
#include <interfaces/audio.h>
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "drivers/SPI/spi_zephyr.h"
#include "controller.h"
#include "dsp.h"

static const hwInfo_t hwInfo = {
    .name = "c62",
    .hw_version = 0,
    .uhf_band = 1,
    .vhf_band = 1,
    .uhf_maxFreq = 480,
    .uhf_minFreq = 400,
    .vhf_maxFreq = 174,
    .vhf_minFreq = 118,
};

// ADC
static int32_t adc_vref = 0;

/*
 * The charge detection input has three levels, taken from the vendor
 * firmware: below 380 mV there is no charger, 400 to 1000 mV means charging,
 * above 1030 mV means the charger has finished.
 */
#define CHARGE_NONE_MV 380
#define CHARGE_BUSY_MV 400
#define CHARGE_BUSY_MAX_MV 1000
#define CHARGE_FULL_MV 1030

enum charge_state { CHARGE_NONE, CHARGE_BUSY, CHARGE_FULL };
static enum charge_state charge_state = CHARGE_NONE;
static int32_t charge_input_mv = 0;
/* Last reading before the radio was switched on, -1 when there is none. */
static int32_t charge_off_mv = -1;

static void charge_update(int32_t mv)
{
    static const char *const names[] = { "stopped", "started", "complete" };
    enum charge_state next = charge_state;

    charge_input_mv = mv;

    /* Between two levels, keep the last state. */
    if (mv > CHARGE_FULL_MV)
        next = CHARGE_FULL;
    else if (mv >= CHARGE_BUSY_MV && mv < CHARGE_BUSY_MAX_MV)
        next = CHARGE_BUSY;
    else if (mv < CHARGE_NONE_MV)
        next = CHARGE_NONE;

    if (next != charge_state) {
        charge_state = next;
        printk("\n** Charging %s (%d mV) **\n", names[next], (int)mv);
    }
}

/**
 * Re-apply the ADC pin configuration, which the DSP firmware overwrites when
 * it starts.
 */
static void battery_restore_pins(void)
{
    struct adc_csk6_cfg {
        uint8_t pin;
        const struct pinctrl_dev_config *pcfg;
    };
    const struct adc_csk6_cfg *config = adc_dev->config;
    pinctrl_apply_state(config->pcfg, PINCTRL_STATE_DEFAULT);
}

static int battery_init(void)
{
    if (!device_is_ready(adc_dev)) {
        printk("ADC device not ready\n");
        return -1;
    }

    battery_restore_pins();

    // Configure ADC channel
    struct adc_channel_cfg channel_cfg = {
        .gain = ADC_GAIN_1,
        .reference = ADC_REF_INTERNAL,
        .channel_id = 2, // ADC2 channel (pin B08)
    };

    int ret = adc_channel_setup(adc_dev, &channel_cfg);
    if (ret < 0) {
        printk("Failed to setup ADC channel: %d\n", ret);
        return -2;
    }

    channel_cfg.channel_id = 1; // ADC1 channel (Charge detection)

    ret = adc_channel_setup(adc_dev, &channel_cfg);
    if (ret < 0) {
        printk("Failed to setup ADC channel: %d\n", ret);
        return -2;
    }

    // Read ADC reference voltage if supported
    adc_vref = adc_ref_internal(adc_dev);

    return 0;
}

/*
 * The PTT pad (GPIOA_15) also receives the programming cable's host TX
 * line. Bytes from the host toggle it every few microseconds, a hand on
 * the key at most a few times (bounce), and a held key not at all. An
 * interrupt on both edges stamps the last edge, and:
 *
 * - the key counts as pressed only once the pad has stayed low without
 *   an edge for PTT_SETTLE_MS, so serial bytes never key the
 *   transmitter (a frame is never low that long);
 * - WAKE_WINDOWS windows of WAKE_WINDOW_MS in a row with WAKE_EDGES
 *   edges or more are the host's wake burst (0x55 at 115200 baud gives
 *   ~1150 edges per window, for 200 ms): the codeplug link starts by
 *   itself, with no key pressed on the radio. A key gives a few edges,
 *   and an APRS or other frame from a host lasts less than 50 ms.
 *
 * While the pad is the UART RXD (codeplug link, KISS), the key reads
 * released. The wake burst is not looked for while the sonde app sends
 * on the cable (its Android app keeps writing keepalives).
 */
#define PTT_SETTLE_MS 30u
#define WAKE_EDGES 300u
#define WAKE_WINDOW_MS 10u
#define WAKE_WINDOWS 5u

static struct gpio_callback ptt_cb;
static volatile uint32_t ptt_edge_ms;
static volatile bool ptt_uart;
static volatile bool wake_allowed = true;
static uint32_t wake_win_ms, wake_win_edges, wake_streak;

static void ptt_watch(bool on);

#ifdef CONFIG_C62_CODEPLUG_LINK
#include "c62_codeplug_link.h"

static void wake_fn(struct k_work *w)
{
    (void)w;
    if (!ptt_uart && wake_allowed)
        c62_codeplug_link_wake();
    else if (!ptt_uart)
        ptt_watch(true); /* the ISR stopped it; nobody else restarts it */
}

static K_WORK_DEFINE(wake_work, wake_fn);
#endif

static void ptt_edge(const struct device *dev, struct gpio_callback *cb,
                     uint32_t pins)
{
    uint32_t now = k_uptime_get_32();

    (void)dev;
    (void)cb;
    (void)pins;
    ptt_edge_ms = now;
#ifdef CONFIG_C62_CODEPLUG_LINK
    if (!wake_allowed)
        return;
    if (now - wake_win_ms >= WAKE_WINDOW_MS) {
        /* A dense window right before this one extends the streak. */
        if (now - wake_win_ms < 2u * WAKE_WINDOW_MS
            && wake_win_edges >= WAKE_EDGES)
            wake_streak++;
        else
            wake_streak = 0;
        wake_win_ms = now;
        wake_win_edges = 0;
    }
    if (++wake_win_edges == WAKE_EDGES
        && wake_streak >= WAKE_WINDOWS - 1u) {
        gpio_pin_interrupt_configure_dt(&button_ptt, GPIO_INT_DISABLE);
        k_work_submit(&wake_work);
    }
#endif
}

static void ptt_watch(bool on)
{
#ifndef C62_REMOTE
    wake_win_edges = 0;
    wake_streak = 0;
    gpio_pin_interrupt_configure_dt(&button_ptt,
                                    on ? GPIO_INT_EDGE_BOTH
                                       : GPIO_INT_DISABLE);
#else
    (void)on;
#endif
}

void c62_pttPadUart(bool uart)
{
    ptt_uart = uart;
    ptt_watch(!uart);
}

void c62_pcWakeAllow(bool allow)
{
    wake_allowed = allow;
    if (!ptt_uart)
        ptt_watch(true);
}

void platform_init_csk6()
{
    /* Settings and VFO storage, read by state_init() */
    nvm_init();

    // Configure the PTT key as input with pull-up
    gpio_pin_configure_dt(&button_ptt, GPIO_INPUT);
    gpio_init_callback(&ptt_cb, ptt_edge, BIT(button_ptt.pin));
    gpio_add_callback(button_ptt.port, &ptt_cb);
    ptt_watch(true);

    // Configure light pins as outputs and set initial state
    gpio_pin_configure_dt(&led_white, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&led_green, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&led_keyboard, GPIO_OUTPUT_INACTIVE);

    /* Init ADC for Battery reading */
    battery_init();

    /* C62 can boot with power button off when charging.
     * That's why we put a wait here until the power button is switched on.
     * The green LED is on during the charge and goes out when the battery
     * is full. Red is tied to the PA, so it cannot be mixed in to make
     * orange without transmitting.
     */
    int32_t last_mv = -1;
    do {
        sleepFor(0, 100);
        (void) platform_getVbat();
        /* One reading late: the switch may have moved before this one. */
        charge_off_mv = last_mv;
        last_mv = charge_input_mv;
        if (charge_state == CHARGE_BUSY)
            platform_ledOn(GREEN);
        else
            platform_ledOff(GREEN);
    } while (!platform_pwrButtonStatus());
    platform_ledOff(GREEN);

    // Enable keyboard backlight
    gpio_pin_set_dt(&led_keyboard, 1);

    /* Initialise BK4819 SPI bus and transceiver */
    spiZephyr_init(c62_bk4819.spi);
    bk4819_init(&c62_bk4819);

    /*
     * Start the DSP only now, after the BK4819 microphone input has settled.
     * The battery reading also tells the power knob state, so restore its
     * pins once the DSP is up.
     */
    int ret = lsf_dsp_init();
    if (ret == 0)
        ret = lsf_controller_init();

    battery_restore_pins();

    /* Initialise audio, which runs on the DSP */
    if (ret == 0)
        audio_init();
    else
        printk("DSP start failed, no audio: %d\n", ret);
}

void platform_terminate()
{
    /*
     * C62 does not have a proper power on/off mechanism and the MCU is
     * always powered. Thus, for turn off, perform a system reset.
     * sys_reboot() goes through the CSK6 SoC code, which also resets the
     * peripherals and pulls the boot pins up; NVIC_SystemReset() alone
     * resets the core only, and the radio could stay frozen on its last
     * screen after a PC link commit.
     */
    sys_reboot(SYS_REBOOT_COLD);
    while (1)
        ;
}

/**
 * Read battery voltage using ADC2 on pin B08
 * @return: Battery voltage in millivolts (mV), or 0 on error
 */
uint16_t platform_getVbat()
{
#define ADC_NUM_CHANNELS 2
    static int16_t adc_raw_buffer[ADC_NUM_CHANNELS];
    static struct adc_sequence sequence = {
        /* individual channels will be added below */
        /* BIT(2) Channel 2 (BAT_DET), BIT(1) Channel 1 (Charge detection) */
        .channels = BIT(2) | BIT(1),
        .buffer = adc_raw_buffer,
        /* buffer size in bytes, not number of samples */
        .buffer_size = sizeof(adc_raw_buffer),
        .resolution = 11, // 11-bit resolution
    };

    // Reset ADC channels to read
    sequence.channels = BIT(1) | BIT(2);

    // Read ADC value
    int ret = adc_read(adc_dev, &sequence);
    if (ret < 0) {
        printk("Failed to read ADC: %d\n", ret);
        return 0;
    }

    int32_t charge_mv = adc_raw_buffer[0] - 2048;
    adc_raw_to_millivolts(adc_vref, ADC_GAIN_1, 11, &charge_mv);
    charge_update(charge_mv);

    int32_t bat_det_value =
        adc_raw_buffer[1]
        - 2048; // Adjust for 11-bit ADC with bipolar range (-2048 to 2047)
    adc_raw_to_millivolts(adc_vref, ADC_GAIN_1, 11 /* adb resolution */,
                          &bat_det_value);

    // Adapt for voltage divider 200K and 100K
    uint32_t battery_voltage_mv = bat_det_value * 3;

    //printk("Battery: %d mV\n", battery_voltage_mv);
    return (uint16_t)battery_voltage_mv;
}

bool platform_isCharging(void)
{
    return charge_state != CHARGE_NONE;
}

bool platform_isCharged(void)
{
    return charge_state == CHARGE_FULL;
}

int c62_chargeOffMv(void)
{
    return (int)charge_off_mv;
}

int c62_chargeInputMv(void)
{
    return (int)charge_input_mv;
}

uint8_t platform_getMicLevel()
{
    return 0;
}

uint8_t platform_getVolumeLevel()
{
    return 0;
}

int8_t platform_getChSelector()
{
    return 0;
}

bool platform_getPttStatus()
{
#ifdef C62_REMOTE
    /* The PTT pad carries the remote control's UART RX */
    return false;
#endif
    if (ptt_uart || gpio_pin_get_dt(&button_ptt) <= 0)
        return false;
    return k_uptime_get_32() - ptt_edge_ms >= PTT_SETTLE_MS;
}

bool platform_pwrButtonStatus()
{
    /* Return true if battery voltage is above 3V.
     * If a voltage lower than 3V would be used for comparison,
     * the radio would take longer to detect the power off when
     * the charger is connected.
    */
    return platform_getVbat() > 3000;
}

void platform_ledOn(led_t led)
{
    switch (led) {
        case WHITE:
            gpio_pin_set_dt(&led_white, 1);
            break;
        case GREEN:
            gpio_pin_set_dt(&led_green, 1);
            break;
        case RED:
            // Controlled by PA activation
            break;
        default:
            break;
    }
}

void platform_ledOff(led_t led)
{
    switch (led) {
        case WHITE:
            gpio_pin_set_dt(&led_white, 0);
            break;
        case GREEN:
            gpio_pin_set_dt(&led_green, 0);
            break;
        case RED:
            // Controlled by PA dactivation
            break;
        default:
            break;
    }
}

void platform_setKeyboardBacklight(bool on)
{
    gpio_pin_set_dt(&led_keyboard, on ? 1 : 0);
}

/*
 * Tone through the codec, not the BK4819. The chip's beep mutes the
 * receiver until the next retune, and its AF pin is not the speaker.
 */
#define C62_BEEP_RATE 8000
#define C62_BEEP_SAMPLES 1600

static int16_t c62_beep_buf[C62_BEEP_SAMPLES];
static pathId c62_beep_path = -1;
static streamId c62_beep_stream = -1;

static void c62_beep_fill(uint16_t freq)
{
    uint16_t period;
    uint16_t i;

    if (freq < 200)
        freq = 200;
    if (freq > 3000)
        freq = 3000;
    period = (uint16_t)(C62_BEEP_RATE / freq);
    if (period < 2)
        period = 2;
    for (i = 0; i < C62_BEEP_SAMPLES; i++) {
        c62_beep_buf[i] = ((i % period) < (period / 2)) ? 7000 : -7000;
    }
}

void platform_beepStart(uint16_t freq)
{
    platform_beepStop();
    c62_beep_fill(freq);
    c62_beep_path = audioPath_request(SOURCE_MCU, SINK_SPK, PRIO_PROMPT);
    if (c62_beep_path < 0)
        return;
    c62_beep_stream = audioStream_start(c62_beep_path, c62_beep_buf,
                                        C62_BEEP_SAMPLES, C62_BEEP_RATE,
                                        STREAM_OUTPUT | BUF_LINEAR);
    if (c62_beep_stream < 0) {
        audioPath_release(c62_beep_path);
        c62_beep_path = -1;
    }
}

void platform_beepStop()
{
    if (c62_beep_stream >= 0) {
        audioStream_terminate(c62_beep_stream);
        c62_beep_stream = -1;
    }
    if (c62_beep_path >= 0) {
        audioPath_release(c62_beep_path);
        c62_beep_path = -1;
    }
}

const hwInfo_t *platform_getHwInfo()
{
    return &hwInfo;
}

#include <zephyr/drivers/uart.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>

/*
 * The console UART is the programming cable. An app that sends data on
 * it (loadable apps: sonde frames, KISS) must own it alone: APRSdroid and the sonde
 * Android app treat every byte as protocol. Deactivating the UART log
 * backend is not enough (IMMEDIATE logs and stdout still escape), so
 * the printk/stdout hooks are replaced with a sink while muted.
 */
extern void __printk_hook_install(int (*fn)(int));
extern void __stdout_hook_install(int (*fn)(int));

static int c62_null_out(int c)
{
    return c;
}

static int c62_uart_out(int c)
{
    const struct device *uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));

    if (!device_is_ready(uart))
        return c;
    if (c == '\n')
        uart_poll_out(uart, '\r');
    uart_poll_out(uart, (unsigned char)c);
    return c;
}

void c62_consoleMute(bool mute)
{
    /*
     * Disable every log backend (not only "log_backend_uart" by name):
     * a missed name left the cable full of DBG lines that APRSdroid
     * and the sonde app took as protocol (KISS noise, 0x08=0 frames).
     */
    STRUCT_SECTION_FOREACH(log_backend, backend) {
        if (mute)
            log_backend_disable(backend);
        else
            log_backend_enable(backend, backend->cb->ctx,
                               CONFIG_LOG_MAX_LEVEL);
    }

    if (mute) {
        __printk_hook_install(c62_null_out);
        __stdout_hook_install(c62_null_out);
    } else {
        __printk_hook_install(c62_uart_out);
        __stdout_hook_install(c62_uart_out);
    }
}

/*
 * The cable's rate while an app owns it (core/app_host.h); 0 gives the
 * console its own rate back.
 */
void c62_consoleBaud(uint32_t baud)
{
    const struct device *uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
    struct uart_config cfg;

    if (baud == 0)
        baud = DT_PROP(DT_CHOSEN(zephyr_console), current_speed);
    if (!device_is_ready(uart) || uart_config_get(uart, &cfg) != 0)
        return;
    if (cfg.baudrate == baud)
        return;
    /* Let the last byte leave at the old rate. */
    k_msleep(2);
    cfg.baudrate = baud;
    uart_configure(uart, &cfg);
}

