/*
 * NodeFlight - platform for embedded control systems
 * Copyright (C) Max Sikström
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "core/log.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "platform/rp2350/peripheral/uart.h"
#include "platform/rp2350/resource/gpio.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include "RP2350.h"
#include "hardware/resets.h"
#include "hardware/structs/uart.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* All pages are of the RP2350 datasheet, edition 2026-11-19 */

#define UART_IRQ_PRIORITY 10

/* The divider of the baud rate has 6 fraction bits, and its integer part is 1 to 65535 (12.1.3, pages 873-874) */
#define UART_DIV_MIN (UART_UARTFBRD_BAUD_DIVFRAC_BITS + 1)
#define UART_DIV_MAX (UINT32_C(65535) * UART_DIV_MIN)

/*
 * Trigger levels of the FIFOs of 32 bytes (UARTIFLS, page 886). RX from 4 bytes: 28 characters of time to serve the
 * interrupt, and a low delay. TX down to 4 bytes: a late refill only leaves a gap between two characters.
 */
#define UART_IFLS ((0 << UART_UARTIFLS_RXIFLSEL_LSB) | (0 << UART_UARTIFLS_TXIFLSEL_LSB))

static int uart_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config);

static int uart_tx_write_null(
    if_serial_t *iface,
    const void *buf,
    int bytes);

static int uart_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes);

static void uart_tx_wait_done_null(
    if_serial_t *iface,
    rtos_tick_t timeout);

static void uart_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout);

static int uart_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout);

static uint32_t uart_get_rx_lost(const if_serial_t *iface);

static uart_if_t *uart_ifs[PERIPHERAL_INDEX_UART_UNITS] = {0};

int uart_init(
    if_header_t *iface)
{
    uart_if_t *if_uart = (uart_if_t *) iface;

    if_uart->header.configure = uart_configure;
    if_uart->header.tx_write = uart_tx_write_null;
    if_uart->header.tx_wait_done = uart_tx_wait_done_null;
    if_uart->header.rx_read = uart_rx_read;
    if_uart->header.get_rx_lost = uart_get_rx_lost;

    if_uart->def = *((const uart_def_t *) if_uart->header.header.peripheral->storage);

    uart_ifs[if_uart->def.id] = if_uart;
    return 0;
}

/**
 * Returns the divider of clk_peri / 16, in 1/64, for the nearest baud rate; 0 if it is out of range
 */
static uint32_t uart_calc_div(
    uint32_t baudrate)
{
    uint32_t div;

    if (baudrate == 0) {
        return 0;
    }
    /* clk_peri runs at clk_sys (platform.c), 150 MHz: the product fits */
    div = (SystemCoreClock * 8 / baudrate + 1) / 2;
    return (div < UART_DIV_MIN || div > UART_DIV_MAX) ? 0 : div;
}

/**
 * Allocates a buffer at the first configure that needs it. The heap has no free, so a later configure reuses the buffer
 * and cannot change its size
 */
static int uart_configure_buffer(
    uint8_t **buf,
    uint16_t *buf_size,
    uint16_t size)
{
    if (*buf != NULL) {
        if (*buf_size == size) {
            return 0;
        }
        log_synced_println("[uart error]: Other buffer size at second configure");
        return -1;
    }
    if (rtos_alloc((void **) buf, size) < 0) {
        return -1;
    }
    *buf_size = size;
    return 0;
}

int uart_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    uart_hw_t *reg = if_uart->def.reg;
    if_rs_t *rscs = if_uart->header.header.rscs;
    uint32_t div = uart_calc_div(config->baudrate);
    uint32_t cr = UART_UARTCR_UARTEN_BITS;
    uint32_t imsc = 0;
    /* Size 0 is a direction that is not used. A ring holds one byte less than its size, so an RX ring of 1 is none */
    bool tx_en = !if_rs_is_none(&rscs[UART_ARG_PIN_TX]) && config->tx_buf_size > 0;
    bool rx_en = !if_rs_is_none(&rscs[UART_ARG_PIN_RX]) && config->rx_buf_size > 1;

    if (div == 0) {
        log_synced_println("[uart error]: Baud rate %lu out of range", (unsigned long) config->baudrate);
        return -1;
    }
    if (tx_en && config->tx_buf_size == 1) {
        log_synced_println("[uart error]: TX buffer size 1, minimum 2");
        return -1;
    }

    /* Before any register changes: a refused configure leaves the port as it is */
    if ((tx_en && uart_configure_buffer(&if_uart->tx_buf, &if_uart->tx_buf_size, config->tx_buf_size) != 0) ||
        (rx_en && uart_configure_buffer(&if_uart->rx_buf, &if_uart->rx_buf_size, config->rx_buf_size) != 0)) {
        return -1;
    }

    /* The line control register changes only while the UART is stopped, so each configure starts from the reset */
    NVIC_DisableIRQ(if_uart->def.IRQn);
    reset_block_mask(if_uart->def.reset_bits);
    unreset_block_mask_wait_blocking(if_uart->def.reset_bits);

    if_uart->config = *config;

    if (tx_en) {
        if_uart->tx_buf_head = 0;
        if_uart->tx_buf_tail = 0;
        if_uart->header.tx_write = uart_tx_write;
        if_uart->header.tx_wait_done = uart_tx_wait_done;
        cr |= UART_UARTCR_TXE_BITS;
        imsc |= UART_UARTIMSC_TXIM_BITS;
    }

    /* The receive interrupt comes at the trigger level, the timeout interrupt for the bytes below it */
    if (rx_en) {
        if_uart->rx_buf_head = 0;
        if_uart->rx_buf_tail = 0;
        if_uart->rx_lost = 0;
        cr |= UART_UARTCR_RXE_BITS;
        imsc |= UART_UARTIMSC_RXIM_BITS | UART_UARTIMSC_RTIM_BITS;
    }

    /* The write of UARTLCR_H takes over the divider (uart_set_baudrate() of the SDK, page 881) */
    reg->ibrd = div / UART_DIV_MIN;
    reg->fbrd = div % UART_DIV_MIN;
    reg->lcr_h = (3 << UART_UARTLCR_H_WLEN_LSB) | UART_UARTLCR_H_FEN_BITS;
    reg->ifls = UART_IFLS;
    reg->imsc = imsc;

    /*
     * Before the enable: RX is the logical OR of the pins that select it (9.4, page 540), low as at a start bit while
     * none does
     */
    gpio_configure_alternative(
        &rscs[UART_ARG_PIN_TX], GPIO_PAD_PULL_NONE, (config->flags & IF_SERIAL_INVERTED_TX) ? GPIO_INVERT_OUT : 0);
    gpio_configure_alternative(
        &rscs[UART_ARG_PIN_RX], GPIO_PAD_PULL_NONE, (config->flags & IF_SERIAL_INVERTED_RX) ? GPIO_INVERT_IN : 0);

    reg->cr = cr;

    NVIC_ClearPendingIRQ(if_uart->def.IRQn);
    NVIC_SetPriority(if_uart->def.IRQn, UART_IRQ_PRIORITY);
    NVIC_EnableIRQ(if_uart->def.IRQn);

    return 0;
}

int uart_tx_write_null(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    /* Not started, error */
    return -1;
}

/**
 * Waits until at most level bytes are left in the TX ring, at most until the timeout
 */
static inline void uart_tx_wait_ring(
    uart_if_t *if_uart,
    uint16_t level,
    TimeOut_t *start,
    rtos_tick_t *left)
{
    if_uart->tx_wake_level = level;
    if_uart->tx_task = rtos_task_current();
    /* The handler checks the level now; while bytes are left in the ring, the FIFO is full and interrupts again */
    NVIC_SetPendingIRQ(if_uart->def.IRQn);

    /* Other drivers of the task notify RTOS_NOTIFY_DRIVER as well; only a ring at the level clears tx_task */
    while (if_uart->tx_task != NULL && pdFALSE == xTaskCheckForTimeOut(start, left)) {
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, *left);
    }
    if_uart->tx_task = NULL;
}

int uart_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    uint16_t size = if_uart->tx_buf_size;
    const uint8_t *ptr = buf;
    int bytes_left = bytes;

    while (bytes_left > 0) {
        uint16_t tail = if_uart->tx_buf_tail;
        uint16_t head = if_uart->tx_buf_head;
        /* The free slots up to the end of the buffer, without the one before the head */
        int count = (head > tail) ? head - tail - 1 : size - tail - (head == 0 ? 1 : 0);

        if (count == 0) {
            /* Full. Half a ring is left to send while the task fills the other half */
            TimeOut_t start;
            rtos_tick_t left = RTOS_WAIT_FOREVER;
            vTaskSetTimeOutState(&start);
            uart_tx_wait_ring(if_uart, (size - 1) / 2, &start, &left);
            continue;
        }
        if (count > bytes_left) {
            count = bytes_left;
        }
        memcpy(&if_uart->tx_buf[tail], ptr, count);
        /* The interrupt handler reads tx_buf after it sees the new tail */
        rtos_compiler_barrier();
        tail += count;
        if_uart->tx_buf_tail = (tail == size) ? 0 : tail;

        ptr += count;
        bytes_left -= count;
    }

    /* The TX interrupt comes only when the FIFO drains through its trigger level (page 879), so not for the first bytes */
    NVIC_SetPendingIRQ(if_uart->def.IRQn);
    return bytes;
}

/* TX disabled: nothing to drain */
void uart_tx_wait_done_null(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
}

/*
 * No interrupt marks the end of the last stop bit. BUSY does: it is set from the first byte in the FIFO until then
 * (page 874). Once the ring is empty, at most the 32 bytes of the FIFO and the one in the shift register are left, and
 * the task polls BUSY once per tick.
 */
void uart_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    rtos_tick_t left = timeout;
    TimeOut_t start;

    vTaskSetTimeOutState(&start);
    uart_tx_wait_ring(if_uart, 0, &start, &left);

    while ((if_uart->def.reg->fr & UART_UARTFR_BUSY_BITS) && pdFALSE == xTaskCheckForTimeOut(&start, &left)) {
        rtos_delay(1);
    }
}

int uart_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    rtos_tick_t left = timeout;
    TimeOut_t start;
    int out_size;
    uint16_t tail;
    if_uart->rx_task = rtos_task_current();

    /*
     * The interrupt handler notifies rx_task also while it does not wait, which ends its next wait at once. Returning
     * 0 then reads as a timeout to the caller, such as a signal loss to fport
     */
    vTaskSetTimeOutState(&start);
    while (if_uart->rx_buf_head == if_uart->rx_buf_tail && pdFALSE == xTaskCheckForTimeOut(&start, &left)) {
        rtos_task_notify_wait(RTOS_NOTIFY_RX, 0, NULL, left);
    }
    out_size = 0;
    tail = if_uart->rx_buf_tail;
    while (tail != if_uart->rx_buf_head && out_size < dst_size) {
        uint8_t c;
        /* Load the byte after the head check, and before the tail store releases the slot */
        rtos_compiler_barrier();
        c = if_uart->rx_buf[tail];
        rtos_compiler_barrier();
        dst[out_size++] = c;
        tail++;
        if (tail == if_uart->rx_buf_size) {
            tail = 0;
        }
        /* Store each byte, so the interrupt handler sees the space at once */
        if_uart->rx_buf_tail = tail;
        if ((if_uart->config.flags & IF_SERIAL_HAS_FRAME_DELIMITER) && c == if_uart->config.frame_delimiter) {
            break;
        }
    }
    return out_size;
}

uint32_t uart_get_rx_lost(
    const if_serial_t *iface)
{
    return ((const uart_if_t *) iface)->rx_lost;
}

/* Moves the bytes of the RX FIFO to the ring until the FIFO is empty; it stays empty while RX is not enabled */
static inline void uart_irq_rx(
    uart_if_t *if_uart)
{
    uart_hw_t *reg = if_uart->def.reg;
    bool any = false;
    bool delimiter = false;
    uint16_t size = if_uart->rx_buf_size;
    uint16_t head = if_uart->rx_buf_head;
    uint16_t tail = if_uart->rx_buf_tail;

    while (!(reg->fr & UART_UARTFR_RXFE_BITS)) {
        uint32_t data = reg->dr;
        uint8_t rx_byte = data;
        uint16_t next = (head + 1 == size) ? 0 : head + 1;

        /* The bytes before this one were lost in the FIFO */
        if (data & UART_UARTDR_OE_BITS) {
            if_uart->rx_lost++;
        }
        /* On a full ring keep the older bytes, which the reader has not consumed yet */
        if (next != tail) {
            if_uart->rx_buf[head] = rx_byte;
            head = next;
        } else {
            if_uart->rx_lost++;
        }
        any = true;
        delimiter = delimiter || rx_byte == if_uart->config.frame_delimiter;
    }
    if (any) {
        rtos_task_t *task = if_uart->rx_task;
        uint16_t used = (head >= tail) ? head - tail : head + size - tail;

        rtos_compiler_barrier();
        if_uart->rx_buf_head = head;

        /* With a delimiter, wake up at the end of a frame, or close to a full ring */
        if (task != NULL &&
            (!(if_uart->config.flags & IF_SERIAL_HAS_FRAME_DELIMITER) || delimiter || size - used < size / 4)) {
            rtos_task_notify_from_isr(task, RTOS_NOTIFY_RX, 0);
        }
    }
}

/* Moves the bytes of the ring to the TX FIFO until the ring is empty or the FIFO full; no byte is in the ring without TX */
static inline void uart_irq_tx(
    uart_if_t *if_uart)
{
    uart_hw_t *reg = if_uart->def.reg;
    uint16_t size = if_uart->tx_buf_size;
    uint16_t head = if_uart->tx_buf_head;
    uint16_t tail = if_uart->tx_buf_tail;
    uint16_t used;
    rtos_task_t *task = if_uart->tx_task;

    while (head != tail && !(reg->fr & UART_UARTFR_TXFF_BITS)) {
        reg->dr = if_uart->tx_buf[head];
        head++;
        if (head == size) {
            head = 0;
        }
    }
    rtos_compiler_barrier();
    if_uart->tx_buf_head = head;

    used = (tail >= head) ? tail - head : tail + size - head;
    if (task != NULL && used <= if_uart->tx_wake_level) {
        if_uart->tx_task = NULL;
        rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
    }
}

/*
 * Runs at the interrupts of the UART, and when a task pends it for new bytes in the TX ring.
 *
 * The flags are cleared before the FIFOs are served, so none that is set meanwhile is lost. The RX FIFO is empty at the
 * end: the next byte starts the timeout of 32 bits, or leads through the trigger level. If the TX ring is not empty at
 * the end, the TX FIFO was full after the clear, so it still drains through its trigger level.
 */
static inline void uart_irqhandler(
    uart_if_t *if_uart)
{
    if_uart->def.reg->icr = UART_UARTICR_RTIC_BITS | UART_UARTICR_RXIC_BITS | UART_UARTICR_TXIC_BITS;
    uart_irq_rx(if_uart);
    uart_irq_tx(if_uart);
}

void UART0_IRQ_Handler(
    void)
{
    uart_irqhandler(uart_ifs[0]);
}

void UART1_IRQ_Handler(
    void)
{
    uart_irqhandler(uart_ifs[1]);
}
