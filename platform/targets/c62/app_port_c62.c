/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Loadable apps on the C62 (core/app_host.h): the slots, the app RAM and
 * the programming cable.
 *
 * Slots are read through the flash driver, so a slot just written by the
 * PC link is seen at once. The image runs from PSRAM (OAPP_RAM_BASE, out
 * of every Zephyr region, see c62.dts), which the CSK6 executes from as
 * it does for its own .psramfunc code.
 *
 * The cable is UART2, the console UART, 8N1 at the app's rate. The
 * console is silent while an app owns it, so the cable carries the app's
 * bytes only, and the PC link wake is off. The cable's host TX line
 * arrives on GPIOA_15, which is both UART2 RXD and the PTT button (see
 * c62_remote.c): an app that receives (KISS) turns the pad into UART2
 * RXD, PTT then does nothing and pressing it only sends a break that the
 * app sees as a line error. On closing, the pad goes back to the PTT
 * GPIO.
 *
 * A thread polls the UART every 500 us (a character takes 87 us at
 * 115200): it moves received bytes, with their line errors, into a ring
 * the app reads, and drains a ring of bytes to send.
 */

#include <IOMuxManager.h>
#include <csk6_cm33/include/cache.h>
#include <zephyr/arch/arm/aarch32/cortex_m/cmsis.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/sys_io.h>
#include "core/app_host.h"

void c62_consoleMute(bool mute);
void c62_pttPadUart(bool uart);
void c62_consoleBaud(uint32_t baud);
void c62_pcWakeAllow(bool allow);

BUILD_ASSERT(DT_REG_ADDR(DT_NODELABEL(apps_partition)) == OAPP_AREA_OFFSET,
             "app area offset differs from apps/openrtx_app.h");
BUILD_ASSERT(DT_REG_SIZE(DT_NODELABEL(apps_partition)) == OAPP_AREA_SIZE,
             "app area size differs from apps/openrtx_app.h");
BUILD_ASSERT(DT_REG_ADDR(DT_NODELABEL(psram_ap))
                     + DT_REG_SIZE(DT_NODELABEL(psram_ap))
                 <= OAPP_RAM_BASE,
             "Zephyr PSRAM region overlaps the app RAM");

#define UART_BASE DT_REG_ADDR(DT_CHOSEN(zephyr_console))
#define UART_RBR 0x00
#define UART_LSR 0x14
#define LSR_DR BIT(0)
#define LSR_ERR (BIT(1) | BIT(2) | BIT(3) | BIT(4)) /* OE PE FE BI */

#define RX_RING 1024u /* > 3 KISS frames of 330 bytes */
#define TX_RING 2048u
#define TX_BURST 16u  /* bytes sent per poll, 1.4 ms   */
#define POLL_US 500
#define STACK 1024
#define PRIORITY 6

#define SER_RAM __attribute__((section(".psram_section")))

static uint16_t rx_ring[RX_RING] SER_RAM;
static uint8_t tx_ring[TX_RING] SER_RAM;
static uint8_t stack[STACK] SER_RAM __aligned(8);
static volatile uint32_t rx_wr, rx_rd, tx_wr, tx_rd;
static volatile bool running;
static struct k_thread thread;
static bool started;
static K_MUTEX_DEFINE(tx_lock);

static const struct gpio_dt_spec ptt =
    GPIO_DT_SPEC_GET(DT_NODELABEL(button_ptt), gpios);

static void drain_rx(void)
{
    for (;;) {
        uint32_t lsr = sys_read32(UART_BASE + UART_LSR);
        uint16_t v;

        if (!(lsr & LSR_DR))
            break;
        v = (uint16_t)(sys_read32(UART_BASE + UART_RBR) & 0xFFu);
        if (lsr & LSR_ERR)
            v |= 0x100u;
        if (rx_wr - rx_rd < RX_RING) {
            rx_ring[rx_wr % RX_RING] = v;
            rx_wr++;
        }
    }
}

static void poll_main(void *a, void *b, void *c)
{
    const struct device *uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));

    (void)a;
    (void)b;
    (void)c;
    for (;;) {
        if (!running) {
            k_msleep(50);
            continue;
        }
        drain_rx();
        for (unsigned n = 0; n < TX_BURST && tx_rd != tx_wr; n++) {
            uart_poll_out(uart, tx_ring[tx_rd % TX_RING]);
            tx_rd++;
            drain_rx();
        }
        k_usleep(POLL_US);
    }
}

/* ------------------------------------------------------------ slots */

int app_port_read(uint8_t slot, uint32_t off, void *buf, size_t len)
{
    const struct flash_area *fa = NULL;
    int ret;

    if (slot >= OAPP_SLOTS || off + len > OAPP_SLOT_SIZE)
        return -1;
    if (flash_area_open(FIXED_PARTITION_ID(apps_partition), &fa) != 0)
        return -1;
    ret = flash_area_read(fa, (off_t)(slot * OAPP_SLOT_SIZE + off), buf, len);
    flash_area_close(fa);
    return ret;
}

uint8_t *app_port_ram(void)
{
    return (uint8_t *)OAPP_RAM_BASE;
}

void app_port_sync(void *start, size_t len)
{
    unsigned long a = (unsigned long)start;

    dcache_clean_range(a, a + len);
    __DSB();
    SCB_InvalidateICache();
    __ISB();
}

/* ------------------------------------------------------------ cable */

static bool pad_uart;

bool app_port_serialOpen(uint32_t baud, bool rx)
{
    c62_pcWakeAllow(false);
    c62_consoleMute(true);
    pad_uart = rx;
    if (rx) {
        c62_pttPadUart(true);
        /* GPIOA_15: PTT button -> UART2 RXD (alternate function 3) */
        IOMuxManager_PinConfigure(CSK_IOMUX_PAD_A, 15, CSK_IOMUX_FUNC_ALTER3);
    }
    c62_consoleBaud(baud);
    while (sys_read32(UART_BASE + UART_LSR) & LSR_DR)
        (void)sys_read32(UART_BASE + UART_RBR);
    rx_rd = rx_wr;
    tx_rd = tx_wr;
    running = true;
    if (!started) {
        started = true;
        k_thread_create(&thread, (k_thread_stack_t *)stack, sizeof(stack),
                        poll_main, NULL, NULL, NULL, PRIORITY, 0, K_NO_WAIT);
        k_thread_name_set(&thread, "appser");
    }
    return true;
}

void app_port_serialClose(void)
{
    /* Let the queued bytes go, at most 200 ms. */
    for (int i = 0; i < 40 && tx_rd != tx_wr; i++)
        k_msleep(5);
    running = false;
    k_msleep(2);
    if (pad_uart) {
        /* Back to the PTT button, with its pull-up. */
        IOMuxManager_PinConfigure(CSK_IOMUX_PAD_A, 15, CSK_IOMUX_FUNC_DEFAULT);
        gpio_pin_configure_dt(&ptt, GPIO_INPUT);
        c62_pttPadUart(false);
        pad_uart = false;
    }
    c62_consoleBaud(0);
    c62_consoleMute(false);
    c62_pcWakeAllow(true);
}

void app_port_serialBaud(uint32_t baud)
{
    c62_consoleBaud(baud);
}

size_t app_port_serialRead(uint16_t *buf, size_t cap)
{
    size_t n = 0;

    while (n < cap && rx_rd != rx_wr) {
        buf[n++] = rx_ring[rx_rd % RX_RING];
        rx_rd++;
    }
    return n;
}

void app_port_serialWrite(const uint8_t *buf, size_t len)
{
    if (!running)
        return;
    k_mutex_lock(&tx_lock, K_FOREVER);
    if (TX_RING - (tx_wr - tx_rd) >= len) {
        for (size_t i = 0; i < len; i++)
            tx_ring[(tx_wr + i) % TX_RING] = buf[i];
        tx_wr += len;
    }
    k_mutex_unlock(&tx_lock);
}
