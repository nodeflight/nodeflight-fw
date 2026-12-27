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

#include "core/peripheral.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "platform/nrf52/peripheral/uart.h"
#include "platform/nrf52/resource/gpio.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include "nrf.h"

#include <stddef.h>
#include <string.h>

/* All pages are of the nRF52840 Product Specification v1.7 */

/* Below the edge interrupts of gpio.c, above USB, see FreeRTOSConfig.h */
#define UART_IRQ_PRIORITY 5

typedef struct uart_baudrate_s uart_baudrate_t;

struct uart_baudrate_s {
    uint32_t baudrate;
    uint32_t value;
};

/* The values that BAUDRATE takes (6.34.9.27, page 530) */
static const uart_baudrate_t uart_baudrates[] = {
    {1200, UARTE_BAUDRATE_BAUDRATE_Baud1200},
    {2400, UARTE_BAUDRATE_BAUDRATE_Baud2400},
    {4800, UARTE_BAUDRATE_BAUDRATE_Baud4800},
    {9600, UARTE_BAUDRATE_BAUDRATE_Baud9600},
    {14400, UARTE_BAUDRATE_BAUDRATE_Baud14400},
    {19200, UARTE_BAUDRATE_BAUDRATE_Baud19200},
    {28800, UARTE_BAUDRATE_BAUDRATE_Baud28800},
    {31250, UARTE_BAUDRATE_BAUDRATE_Baud31250},
    {38400, UARTE_BAUDRATE_BAUDRATE_Baud38400},
    {56000, UARTE_BAUDRATE_BAUDRATE_Baud56000},
    {57600, UARTE_BAUDRATE_BAUDRATE_Baud57600},
    {76800, UARTE_BAUDRATE_BAUDRATE_Baud76800},
    {115200, UARTE_BAUDRATE_BAUDRATE_Baud115200},
    {230400, UARTE_BAUDRATE_BAUDRATE_Baud230400},
    {250000, UARTE_BAUDRATE_BAUDRATE_Baud250000},
    {460800, UARTE_BAUDRATE_BAUDRATE_Baud460800},
    {921600, UARTE_BAUDRATE_BAUDRATE_Baud921600},
    {1000000, UARTE_BAUDRATE_BAUDRATE_Baud1M},
};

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

static void uart_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout);

static int uart_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout);

static uart_if_t *uart_ifs[PERIPHERAL_INDEX_UART_UNITS] = {0};

static inline const uart_def_t *uart_get_def(
    const uart_if_t *if_uart)
{
    return if_uart->header.header.peripheral->storage;
}

int uart_init(
    if_header_t *iface)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    uint8_t id = uart_get_def(if_uart)->id;

    if_uart->header.configure = uart_configure;
    if_uart->header.tx_write = uart_tx_write_null;
    if_uart->header.tx_wait_done = uart_tx_wait_done;
    if_uart->header.rx_read = uart_rx_read;

    if (uart_ifs[id] != NULL) {
        /* Already created - error */
        return -1;
    }

    uart_ifs[id] = if_uart;
    return 0;
}

/**
 * Returns the value of BAUDRATE for a baud rate, or 0 if the hardware does not offer the rate
 */
static uint32_t uart_get_baudrate_value(
    uint32_t baudrate)
{
    size_t i;
    for (i = 0; i < sizeof(uart_baudrates) / sizeof(uart_baudrates[0]); i++) {
        if (uart_baudrates[i].baudrate == baudrate) {
            return uart_baudrates[i].value;
        }
    }
    return 0;
}

int uart_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    const uart_def_t *def = uart_get_def(if_uart);
    const if_rs_t *rs_tx = &if_uart->header.header.rscs[UART_ARG_PIN_TX];
    uint32_t baudrate = uart_get_baudrate_value(config->baudrate);
    NRF_GPIO_Type *port;
    uint32_t mask;

    if (baudrate == 0) {
        /* Not cf_error(), which records the end of the load: the modules load on without the port */
        log_println("[uart error]: Unknown baud rate %lu", (unsigned long) config->baudrate);
        return -1;
    }

    if (config->flags & (IF_SERIAL_INVERTED_TX | IF_SERIAL_INVERTED_RX)) {
        log_println("[uart warning]: No inversion on nRF52, needs external inverter");
    }

    /* The UARTE is stopped before it is disabled (6.34.7, page 518), and disabled while PSEL is written (6.34.8, page
     * 519) */
    if_uart->header.tx_write = uart_tx_write_null;
    uart_tx_wait_done(iface, RTOS_WAIT_FOREVER);
    def->reg->ENABLE = UARTE_ENABLE_ENABLE_Disabled << UARTE_ENABLE_ENABLE_Pos;

    if (config->tx_buf_size == 0 || !gpio_get_pin(rs_tx, &port, &mask)) {
        return 0;
    }

    if_uart->tx_buf = rtos_malloc(config->tx_buf_size);
    if_uart->tx_buf_size = config->tx_buf_size;

    /* The idle level is high, also while the UARTE is disabled: the level before the output, so the pin has no low
     * pulse, which reads as a start bit */
    gpio_set_value(port, mask, true);
    gpio_configure_out(port, mask);

    def->reg->PSEL.TXD = gpio_get_psel(rs_tx);
    def->reg->BAUDRATE = baudrate;
    def->reg->CONFIG = (UARTE_CONFIG_HWFC_Disabled << UARTE_CONFIG_HWFC_Pos) |
                       (UARTE_CONFIG_PARITY_Excluded << UARTE_CONFIG_PARITY_Pos) |
                       (UARTE_CONFIG_STOP_One << UARTE_CONFIG_STOP_Pos);
    def->reg->TXD.PTR = (uint32_t) if_uart->tx_buf;

    def->reg->EVENTS_ENDTX = 0;
    def->reg->EVENTS_TXSTOPPED = 0;
    def->reg->INTENSET = UARTE_INTENSET_ENDTX_Msk | UARTE_INTENSET_TXSTOPPED_Msk;

    NVIC_ClearPendingIRQ(def->irqn);
    NVIC_SetPriority(def->irqn, UART_IRQ_PRIORITY);
    NVIC_EnableIRQ(def->irqn);

    def->reg->ENABLE = UARTE_ENABLE_ENABLE_Enabled << UARTE_ENABLE_ENABLE_Pos;

    if_uart->header.tx_write = uart_tx_write;
    return 0;
}

int uart_tx_write_null(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    /* No transmission configured, error */
    return -1;
}

int uart_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    NRF_UARTE_Type *reg = uart_get_def(if_uart)->reg;
    int i;

    for (i = 0; i < bytes; i += if_uart->tx_buf_size) {
        int cur_bytes = bytes - i;
        if (cur_bytes > if_uart->tx_buf_size) {
            cur_bytes = if_uart->tx_buf_size;
        }
        /* The buffer is in use until the previous transmission ends */
        uart_tx_wait_done(iface, RTOS_WAIT_FOREVER);

        /* The EasyDMA does not read flash, where buf can be (6.34.1, page 515) */
        memcpy(if_uart->tx_buf, ((const uint8_t *) buf) + i, cur_bytes);
        reg->TXD.MAXCNT = cur_bytes;
        if_uart->tx_busy = true;
        /* The copy into tx_buf completes before the EasyDMA reads it */
        __DSB();
        reg->TASKS_STARTTX = 1;
    }
    return bytes;
}

/* Returns at once without a transmission, so also before the first write and without a TX pin */
void uart_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    rtos_tick_t left = timeout;
    TimeOut_t start;

    if (!if_uart->tx_busy) {
        return;
    }

    /*
     * Set before the check in the loop, so a transmission that ends between the check and the wait notifies. A wake-up
     * by another driver of the task finds tx_busy still set and waits again
     */
    if_uart->tx_task = rtos_task_current();
    vTaskSetTimeOutState(&start);
    while (if_uart->tx_busy && pdFALSE == xTaskCheckForTimeOut(&start, &left)) {
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, left);
    }
    if_uart->tx_task = NULL;
}

/* No reception: takes the time of a read without data. The callers read in a loop, and add the result to a length */
int uart_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    rtos_delay(timeout);
    return 0;
}

/*
 * A transmission ends in two steps. ENDTX tells that the EasyDMA is finished with the buffer (6.34.1, page 515).
 * TXSTOPPED, the answer to STOPTX, tells that the transmitter has stopped, so the last byte is on the wire; from then
 * on it also takes the least power (6.34.2, page 516).
 */
static inline void uart_irqhandler(
    uart_if_t *if_uart,
    NRF_UARTE_Type *reg)
{
    if (reg->EVENTS_ENDTX != 0) {
        reg->EVENTS_ENDTX = 0;
        reg->TASKS_STOPTX = 1;
    }
    /* This read, and the one below, also lets the clear before it reach the NVIC (6.1.8, page 104) */
    if (reg->EVENTS_TXSTOPPED != 0) {
        rtos_task_t *task;

        reg->EVENTS_TXSTOPPED = 0;
        (void) reg->EVENTS_TXSTOPPED;

        if_uart->tx_busy = false;
        task = if_uart->tx_task;
        if (task != NULL) {
            rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
        }
    }
}

void UART0_UARTE0_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[0], NRF_UARTE0);
}

void UARTE1_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[1], NRF_UARTE1);
}
