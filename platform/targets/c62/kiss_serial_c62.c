/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The programming cable as the KISS link (rtx/kiss_tnc.h), 115200 baud
 * 8N1 on UART2, the console UART.
 *
 * The cable's host TX line arrives on GPIOA_15, which is both UART2 RXD
 * and the PTT button (see c62_remote.c). While the KISS TNC runs, the
 * pad is UART2 RXD: PTT does nothing, and pressing it only sends a break
 * that the KISS parser drops. On leaving, the pad goes back to the PTT
 * GPIO. The console is silent meanwhile, so the cable carries KISS only.
 *
 * A thread polls the UART every 500 us (a character takes 87 us): it
 * moves received bytes, with their line errors, into a ring the RTX
 * thread reads, and drains a ring of bytes to send.
 */

#include <IOMuxManager.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/sys_io.h>
#include "rtx/kiss_tnc.h"

void c62_consoleMute(bool mute);
void c62_pttPadUart(bool uart);
void c62_consoleBaud(uint32_t baud);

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

#define KISS_RAM __attribute__((section(".psram_section")))

static uint16_t rx_ring[RX_RING] KISS_RAM;
static uint8_t tx_ring[TX_RING] KISS_RAM;
static uint8_t stack[STACK] KISS_RAM __aligned(8);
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

void kiss_serial_open(bool open)
{
    if (open) {
        c62_consoleMute(true);
        c62_pttPadUart(true);
        /* GPIOA_15: PTT button -> UART2 RXD (alternate function 3) */
        IOMuxManager_PinConfigure(CSK_IOMUX_PAD_A, 15, CSK_IOMUX_FUNC_ALTER3);
        while (sys_read32(UART_BASE + UART_LSR) & LSR_DR)
            (void)sys_read32(UART_BASE + UART_RBR);
        rx_rd = rx_wr;
        tx_rd = tx_wr;
        running = true;
        if (!started) {
            started = true;
            k_thread_create(&thread, (k_thread_stack_t *)stack, sizeof(stack),
                            poll_main, NULL, NULL, NULL, PRIORITY, 0,
                            K_NO_WAIT);
            k_thread_name_set(&thread, "kiss");
        }
        return;
    }

    /* Let the queued bytes go, at most 200 ms. */
    for (int i = 0; i < 40 && tx_rd != tx_wr; i++)
        k_msleep(5);
    running = false;
    k_msleep(2);
    /* Back to the PTT button, with its pull-up. */
    IOMuxManager_PinConfigure(CSK_IOMUX_PAD_A, 15, CSK_IOMUX_FUNC_DEFAULT);
    gpio_pin_configure_dt(&ptt, GPIO_INPUT);
    c62_pttPadUart(false);
    c62_consoleBaud(0);
    c62_consoleMute(false);
}

void kiss_serial_baud(uint32_t baud)
{
    c62_consoleBaud(baud);
}

size_t kiss_serial_read(uint16_t *buf, size_t cap)
{
    size_t n = 0;

    while (n < cap && rx_rd != rx_wr) {
        buf[n++] = rx_ring[rx_rd % RX_RING];
        rx_rd++;
    }
    return n;
}

void kiss_serial_write(const uint8_t *buf, size_t len)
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
