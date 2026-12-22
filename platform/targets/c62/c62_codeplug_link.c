/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * OpenRTX codeplug link (OCPL) v2 on the programming cable.
 *
 * Frame: AA 55 | cmd:u8 | len:u16 LE | payload[len] | crc16_ccitt(cmd..payload)
 *
 * A high-priority thread drains the UART so the UI refresh rate never
 * drops bytes. TX also drains RX between characters.
 *
 * Host → radio: H hello, R read, W write, C commit (reboot), Q quit
 * Radio → host: h/r/w/c/q or e (error)
 *
 * Offsets from C62_CPL_APPS_BASE (bit 31) address the app slots
 * (apps/openrtx_app.h) instead of the storage partition; the hello
 * reply then gives their place and size (21 bytes instead of 11).
 *
 * Two ways in: Menu > Apps > PC link (for tests), or the host's wake
 * burst on the cable (platform.c, c62_pcWake): the link then starts by
 * itself, and ends on Q, on C (reboot) or after 10 s without a frame.
 */

#include "c62_codeplug_link.h"

#include <IOMuxManager.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/sys_io.h>

#include "apps/openrtx_app.h"
#include "core/crc.h"
#include "drivers/NVM/c62_chan_area.h"
#include "drivers/NVM/c62_storage.h"
#include "drivers/NVM/channels_c62.h"
#include <interfaces/platform.h>

void c62_consoleMute(bool mute);
void c62_pttPadUart(bool uart);

#define UART_BASE DT_REG_ADDR(DT_CHOSEN(zephyr_console))
#define UART_RBR  0x00
#define UART_LSR  0x14
#define LSR_DR    BIT(0)

#define SYNC0     0xAAu
#define SYNC1     0x55u
#define MAX_READ  4096u
#define MAX_WRITE 4096u
#define MAX_PAY   (4u + MAX_WRITE)
#define RX_RING   8192u

#define CMD_HELLO  'H'
#define CMD_READ   'R'
#define CMD_WRITE  'W'
#define CMD_COMMIT 'C'
#define CMD_QUIT   'Q'
#define REP_HELLO  'h'
#define REP_READ   'r'
#define REP_WRITE  'w'
#define REP_COMMIT 'c'
#define REP_QUIT   'q'
#define REP_ERR    'e'

#define ERR_CRC    1u
#define ERR_CMD    2u
#define ERR_RANGE  3u
#define ERR_FLASH  4u

#define AUTO_IDLE_MS 10000u /* a woken link ends after 10 s of silence */

#define STACK    2048
#define PRIORITY 5
#define POLL_US  200

#define CPL_RAM __attribute__((section(".psram_section")))

static const struct gpio_dt_spec ptt =
    GPIO_DT_SPEC_GET(DT_NODELABEL(button_ptt), gpios);

static volatile bool running;
static volatile bool woken; /* started by the host's wake burst */
static uint32_t last_frame_ms;
static uint32_t frames, crc_errors;
static bool started;
static enum c62_cpl_status status;
static uint32_t progress;

static uint8_t rx_ring[RX_RING] CPL_RAM;
static volatile uint32_t rx_wr, rx_rd;
static uint8_t page_buf[C62_CPL_PAGE] CPL_RAM;
static uint8_t tx_scratch[8 + MAX_PAY] CPL_RAM;
static uint8_t rd_pay[4 + MAX_READ] CPL_RAM;
static uint8_t parse_buf[8 + MAX_PAY] CPL_RAM;
static uint8_t stack[STACK] CPL_RAM __aligned(8);
static struct k_thread thread;

static void ring_push(uint8_t b)
{
    if (rx_wr - rx_rd >= RX_RING)
        rx_rd++; /* drop oldest on overrun */
    rx_ring[rx_wr % RX_RING] = b;
    rx_wr++;
}

static void drain_rx(void)
{
    for (;;) {
        uint32_t lsr = sys_read32(UART_BASE + UART_LSR);

        if (!(lsr & LSR_DR))
            break;
        ring_push((uint8_t)(sys_read32(UART_BASE + UART_RBR) & 0xFFu));
    }
}

static void uart_put(uint8_t b)
{
    const struct device *uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));

    if (device_is_ready(uart))
        uart_poll_out(uart, b);
    drain_rx();
}

static void uart_write(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++)
        uart_put(p[i]);
}

static void send_frame(uint8_t cmd, const uint8_t *pay, uint16_t len)
{
    uint16_t crc;

    if (len > MAX_PAY)
        return;
    tx_scratch[0] = cmd;
    tx_scratch[1] = (uint8_t)(len & 0xFF);
    tx_scratch[2] = (uint8_t)(len >> 8);
    if (len)
        memcpy(tx_scratch + 3, pay, len);
    crc = crc_ccitt(tx_scratch, 3u + len);

    uart_put(SYNC0);
    uart_put(SYNC1);
    uart_write(tx_scratch, 3u + len);
    uart_put((uint8_t)(crc & 0xFF));
    uart_put((uint8_t)(crc >> 8));
}

static void send_err(uint8_t code)
{
    send_frame(REP_ERR, &code, 1);
    status = C62_CPL_ERROR;
}

/*
 * The area an OCPL offset falls in: the storage partition, or the app
 * slots from C62_CPL_APPS_BASE. *size is the area's size.
 */
static int area_of(uint32_t *off, size_t *size)
{
    if (*off & C62_CPL_APPS_BASE) {
        *off &= ~C62_CPL_APPS_BASE;
        *size = OAPP_AREA_SIZE;
        return FIXED_PARTITION_ID(apps_partition);
    }
    *size = C62_CPL_PART_SIZE;
    return FIXED_PARTITION_ID(storage_partition);
}

/* off + n inside its area. */
static bool in_area(uint32_t off, uint32_t n)
{
    size_t size;

    (void)area_of(&off, &size);
    return n <= size && off <= size - n;
}

static int flash_read(uint32_t off, void *dst, size_t n)
{
    const struct flash_area *fa = NULL;
    size_t size;
    int id = area_of(&off, &size);
    int ret;

    if (flash_area_open(id, &fa) != 0)
        return -1;
    if ((size_t)off + n > fa->fa_size) {
        flash_area_close(fa);
        return -1;
    }
    ret = flash_area_read(fa, (off_t)off, dst, n);
    flash_area_close(fa);
    return ret;
}

static int flash_write_bytes(uint32_t off, const uint8_t *data, size_t len)
{
    const struct flash_area *fa = NULL;
    size_t size;
    int id = area_of(&off, &size);
    off_t offset = (off_t)off;
    int ret = 0;

    if (flash_area_open(id, &fa) != 0)
        return -1;
    if ((size_t)offset + len > fa->fa_size) {
        flash_area_close(fa);
        return -1;
    }

    while (len > 0 && ret == 0) {
        off_t page = offset & ~(off_t)(C62_CPL_PAGE - 1u);
        size_t poff = (size_t)(offset - page);
        size_t n = C62_CPL_PAGE - poff;

        if (n > len)
            n = len;
        ret = flash_area_read(fa, page, page_buf, C62_CPL_PAGE);
        if (ret != 0)
            break;
        memcpy(page_buf + poff, data, n);
        ret = flash_area_erase(fa, page, C62_CPL_PAGE);
        if (ret != 0)
            break;
        ret = flash_area_write(fa, page, page_buf, C62_CPL_PAGE);
        offset += (off_t)n;
        data += n;
        len -= n;
        progress += (uint32_t)n;
        drain_rx();
    }

    flash_area_close(fa);
    return ret;
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void handle_hello(void)
{
    uint8_t pay[29];

    pay[0] = C62_CPL_VERSION;
    pay[1] = (uint8_t)(C62_CPL_PART_SIZE);
    pay[2] = (uint8_t)(C62_CPL_PART_SIZE >> 8);
    pay[3] = (uint8_t)(C62_CPL_PART_SIZE >> 16);
    pay[4] = (uint8_t)(C62_CPL_PART_SIZE >> 24);
    pay[5] = (uint8_t)(C62_CPL_PAGE);
    pay[6] = (uint8_t)(C62_CPL_PAGE >> 8);
    pay[7] = (uint8_t)(C62_CPL_CODEPLUG_SPAN);
    pay[8] = (uint8_t)(C62_CPL_CODEPLUG_SPAN >> 8);
    pay[9] = (uint8_t)(MAX_READ);
    pay[10] = (uint8_t)(MAX_READ >> 8);
    /* The app slots: OCPL offset, size, slot size, ABI. */
    put_u32(pay + 11, C62_CPL_APPS_BASE);
    put_u32(pay + 15, OAPP_AREA_SIZE);
    pay[19] = (uint8_t)(OAPP_SLOT_SIZE >> 12); /* in 4 KiB pages */
    pay[20] = (uint8_t)OAPP_ABI;
    /*
     * The memory channels, outside the span: offset and size in the
     * storage partition (hosts that know them read and write them).
     */
    put_u32(pay + 21, C62_CHAN_AREA_OFF);
    put_u32(pay + 25, C62_CHAN_AREA_SIZE);
    c62_storage_save();
    c62_channels_flush();
    c62_storage_hold(true);
    progress = 0;
    status = C62_CPL_ACTIVE;
    send_frame(REP_HELLO, pay, sizeof(pay));
}

static void handle_read(const uint8_t *pay, uint16_t len)
{
    uint32_t off;
    uint16_t want;

    if (len != 6) {
        send_err(ERR_CMD);
        return;
    }
    off = (uint32_t)pay[0] | ((uint32_t)pay[1] << 8) |
          ((uint32_t)pay[2] << 16) | ((uint32_t)pay[3] << 24);
    want = (uint16_t)pay[4] | ((uint16_t)pay[5] << 8);
    if (want == 0 || want > MAX_READ || !in_area(off, want)) {
        send_err(ERR_RANGE);
        return;
    }
    status = C62_CPL_READING;
    memcpy(rd_pay, pay, 4);
    if (flash_read(off, rd_pay + 4, want) != 0) {
        send_err(ERR_FLASH);
        return;
    }
    progress = (off & ~C62_CPL_APPS_BASE) + want;
    send_frame(REP_READ, rd_pay, (uint16_t)(4u + want));
    status = C62_CPL_ACTIVE;
}

static void handle_write(const uint8_t *pay, uint16_t len)
{
    uint32_t off;
    uint16_t n;
    uint8_t ack[6];

    if (len < 4) {
        send_err(ERR_CMD);
        return;
    }
    off = (uint32_t)pay[0] | ((uint32_t)pay[1] << 8) |
          ((uint32_t)pay[2] << 16) | ((uint32_t)pay[3] << 24);
    n = (uint16_t)(len - 4u);
    if (n == 0 || n > MAX_WRITE || !in_area(off, n)) {
        send_err(ERR_RANGE);
        return;
    }
    status = C62_CPL_WRITING;
    if (flash_write_bytes(off, pay + 4, n) != 0) {
        send_err(ERR_FLASH);
        return;
    }
    ack[0] = pay[0];
    ack[1] = pay[1];
    ack[2] = pay[2];
    ack[3] = pay[3];
    ack[4] = (uint8_t)(n & 0xFF);
    ack[5] = (uint8_t)(n >> 8);
    send_frame(REP_WRITE, ack, 6);
    status = C62_CPL_ACTIVE;
}

static void handle_commit(void)
{
    uint8_t ok = 0;

    send_frame(REP_COMMIT, &ok, 1);
    k_msleep(50);
    platform_terminate();
}

static void handle_quit(void)
{
    send_frame(REP_QUIT, NULL, 0);
    c62_codeplug_link_stop();
}

static void dispatch(uint8_t cmd, const uint8_t *pay, uint16_t len)
{
    switch (cmd) {
    case CMD_HELLO:
        handle_hello();
        break;
    case CMD_READ:
        handle_read(pay, len);
        break;
    case CMD_WRITE:
        handle_write(pay, len);
        break;
    case CMD_COMMIT:
        handle_commit();
        break;
    case CMD_QUIT:
        handle_quit();
        break;
    default:
        send_err(ERR_CMD);
        break;
    }
}

/*
 * Pull one complete frame from the RX ring into parse_buf, or return 0.
 * parse_buf layout matches on-wire after SYNC: cmd lenlo lenhi pay crclo crchi
 */
static bool take_frame(uint8_t *cmd, uint8_t **pay, uint16_t *plen)
{
    while (rx_wr != rx_rd) {
        uint32_t avail = rx_wr - rx_rd;
        uint32_t i;
        uint16_t len;
        uint16_t need;
        uint16_t got, expect;

        /* Find sync */
        while (avail >= 2) {
            uint8_t a = rx_ring[rx_rd % RX_RING];
            uint8_t b = rx_ring[(rx_rd + 1) % RX_RING];

            if (a == SYNC0 && b == SYNC1)
                break;
            rx_rd++;
            avail--;
        }
        if (avail < 5)
            return false;
        len = (uint16_t)rx_ring[(rx_rd + 3) % RX_RING] |
              ((uint16_t)rx_ring[(rx_rd + 4) % RX_RING] << 8);
        if (len > MAX_PAY) {
            rx_rd++;
            continue;
        }
        need = 2u + 3u + len + 2u;
        if (avail < need)
            return false;
        for (i = 0; i < need; i++)
            parse_buf[i] = rx_ring[(rx_rd + i) % RX_RING];
        rx_rd += need;
        expect = crc_ccitt(parse_buf + 2, 3u + len);
        got = (uint16_t)parse_buf[5 + len] |
              ((uint16_t)parse_buf[6 + len] << 8);
        if (got != expect) {
            crc_errors++;
            send_err(ERR_CRC);
            continue;
        }
        frames++;
        last_frame_ms = k_uptime_get_32();
        *cmd = parse_buf[2];
        *plen = len;
        *pay = parse_buf + 5;
        return true;
    }
    return false;
}

static void link_main(void *a, void *b, void *c)
{
    (void)a;
    (void)b;
    (void)c;

    for (;;) {
        if (!running) {
            k_msleep(50);
            continue;
        }
        drain_rx();
        {
            uint8_t cmd;
            uint8_t *pay;
            uint16_t plen;

            while (running && take_frame(&cmd, &pay, &plen))
                dispatch(cmd, pay, plen);
        }
        if (running && woken
            && k_uptime_get_32() - last_frame_ms > AUTO_IDLE_MS)
            c62_codeplug_link_stop();
        k_usleep(POLL_US);
    }
}

static void link_start(bool wake)
{
    if (running)
        return;
    c62_storage_save();
    c62_consoleMute(true);
    c62_pttPadUart(true);
    IOMuxManager_PinConfigure(CSK_IOMUX_PAD_A, 15, CSK_IOMUX_FUNC_ALTER3);
    drain_rx();
    rx_rd = rx_wr;
    progress = 0;
    frames = 0;
    crc_errors = 0;
    woken = wake;
    last_frame_ms = k_uptime_get_32();
    status = C62_CPL_WAIT;
    running = true;
    if (!started) {
        started = true;
        k_thread_create(&thread, (k_thread_stack_t *)stack, sizeof(stack),
                        link_main, NULL, NULL, NULL, PRIORITY, 0,
                        K_NO_WAIT);
        k_thread_name_set(&thread, "ocpl");
    }
}

void c62_codeplug_link_start(void)
{
    link_start(false);
}

void c62_codeplug_link_wake(void)
{
    link_start(true);
}

void c62_codeplug_link_stop(void)
{
    if (!running)
        return;
    running = false;
    k_msleep(2);
    c62_storage_hold(false);
    status = C62_CPL_IDLE;
    progress = 0;
    IOMuxManager_PinConfigure(CSK_IOMUX_PAD_A, 15, CSK_IOMUX_FUNC_DEFAULT);
    gpio_pin_configure_dt(&ptt, GPIO_INPUT);
    c62_pttPadUart(false);
    woken = false;
    c62_consoleMute(false);
}

bool c62_codeplug_link_woken(void)
{
    return running && woken;
}

uint32_t c62_codeplug_link_frames(void)
{
    return frames;
}

uint32_t c62_codeplug_link_crc_errors(void)
{
    return crc_errors;
}

bool c62_codeplug_link_active(void)
{
    return running;
}

void c62_codeplug_link_poll(void)
{
    /* Work runs in the ocpl thread; UI only needs status. */
}

enum c62_cpl_status c62_codeplug_link_status(void)
{
    return status;
}

uint32_t c62_codeplug_link_progress(void)
{
    return progress;
}
