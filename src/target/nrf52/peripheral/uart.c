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
#include "target/nrf52/peripheral/uart.h"
#include "target/nrf52/resource/gpio.h"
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
    uint32_t value_dma;
    uint32_t value_irq;
};

/*
 * The rates that Nordic lists (6.34.9.27, page 530; 6.33.10.23, page 513). The UART and the UARTE have different values
 * for the same rate
 */
static const uart_baudrate_t uart_baudrates[] = {
    {1200, UARTE_BAUDRATE_BAUDRATE_Baud1200, UART_BAUDRATE_BAUDRATE_Baud1200},
    {2400, UARTE_BAUDRATE_BAUDRATE_Baud2400, UART_BAUDRATE_BAUDRATE_Baud2400},
    {4800, UARTE_BAUDRATE_BAUDRATE_Baud4800, UART_BAUDRATE_BAUDRATE_Baud4800},
    {9600, UARTE_BAUDRATE_BAUDRATE_Baud9600, UART_BAUDRATE_BAUDRATE_Baud9600},
    {14400, UARTE_BAUDRATE_BAUDRATE_Baud14400, UART_BAUDRATE_BAUDRATE_Baud14400},
    {19200, UARTE_BAUDRATE_BAUDRATE_Baud19200, UART_BAUDRATE_BAUDRATE_Baud19200},
    {28800, UARTE_BAUDRATE_BAUDRATE_Baud28800, UART_BAUDRATE_BAUDRATE_Baud28800},
    {31250, UARTE_BAUDRATE_BAUDRATE_Baud31250, UART_BAUDRATE_BAUDRATE_Baud31250},
    {38400, UARTE_BAUDRATE_BAUDRATE_Baud38400, UART_BAUDRATE_BAUDRATE_Baud38400},
    {56000, UARTE_BAUDRATE_BAUDRATE_Baud56000, UART_BAUDRATE_BAUDRATE_Baud56000},
    {57600, UARTE_BAUDRATE_BAUDRATE_Baud57600, UART_BAUDRATE_BAUDRATE_Baud57600},
    {76800, UARTE_BAUDRATE_BAUDRATE_Baud76800, UART_BAUDRATE_BAUDRATE_Baud76800},
    {115200, UARTE_BAUDRATE_BAUDRATE_Baud115200, UART_BAUDRATE_BAUDRATE_Baud115200},
    {230400, UARTE_BAUDRATE_BAUDRATE_Baud230400, UART_BAUDRATE_BAUDRATE_Baud230400},
    {250000, UARTE_BAUDRATE_BAUDRATE_Baud250000, UART_BAUDRATE_BAUDRATE_Baud250000},
    {460800, UARTE_BAUDRATE_BAUDRATE_Baud460800, UART_BAUDRATE_BAUDRATE_Baud460800},
    {921600, UARTE_BAUDRATE_BAUDRATE_Baud921600, UART_BAUDRATE_BAUDRATE_Baud921600},
    {1000000, UARTE_BAUDRATE_BAUDRATE_Baud1M, UART_BAUDRATE_BAUDRATE_Baud1M},
};

#define UART_BAUDRATE_MIN 1200
#define UART_BAUDRATE_MAX 1000000
#define UART_CLOCK_HZ     16000000

/*
 * Wakes the reader at a pause on the line, which has no event of its own. Counts microseconds from the last byte. Of
 * the timers, TIMER0 and RTC0 are left to a radio stack
 */
#define UART_IDLE_TIMER            NRF_TIMER3
#define UART_IDLE_TIMER_IRQN       TIMER3_IRQn
#define UART_IDLE_TIMER_IRQHandler TIMER3_IRQHandler
#define UART_IDLE_TIMER_PRESCALER  4
#define UART_IDLE_BITS             20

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

static int uart_rx_read_null(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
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
    if_uart->header.rx_read = uart_rx_read_null;

    if_uart->rx_lost = fault_monitor_register("serial.lost", iface->peripheral->tag);
    if (if_uart->rx_lost == NULL) {
        return -1;
    }

    uart_ifs[id] = if_uart;
    return 0;
}

/**
 * Returns the value of BAUDRATE for a baud rate, or 0 if the rate is out of range
 *
 * The hardware divides its clock by 2^32 / BAUDRATE, rounded down (measured from 1200 to 1000000 baud), so a rate that
 * Nordic does not list gets the closest divisor.
 */
static uint32_t uart_get_baudrate_value(
    uint32_t baudrate,
    uart_mode_t mode)
{
    uint32_t divisor;
    size_t i;

    for (i = 0; i < sizeof(uart_baudrates) / sizeof(uart_baudrates[0]); i++) {
        if (uart_baudrates[i].baudrate == baudrate) {
            return mode == UART_MODE_IRQ ? uart_baudrates[i].value_irq : uart_baudrates[i].value_dma;
        }
    }
    if (baudrate < UART_BAUDRATE_MIN || baudrate > UART_BAUDRATE_MAX) {
        return 0;
    }
    divisor = (UART_CLOCK_HZ + baudrate / 2) / baudrate;
    /* 2^32 / (divisor + 0.5): in the middle of the values that round down to the closest divisor */
    return (uint32_t) ((1ULL << 33) / (2 * divisor + 1));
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

/**
 * Stops the port and resets the registers that the UART and the UARTE share: disabling one resets none of them (6.33.3,
 * page 503)
 */
static void uart_stop(
    uart_if_t *if_uart)
{
    const uart_def_t *def = uart_get_def(if_uart);

    if_uart->header.tx_write = uart_tx_write_null;
    if_uart->header.rx_read = uart_rx_read_null;
    uart_tx_wait_done(&if_uart->header, RTOS_WAIT_FOREVER);

    NVIC_DisableIRQ(def->irqn);
    if (if_uart->mode == UART_MODE_IRQ) {
        NRF_UART0->TASKS_STOPRX = 1;
        NRF_UART0->TASKS_STOPTX = 1;
        NVIC_DisableIRQ(UART_IDLE_TIMER_IRQN);
        UART_IDLE_TIMER->TASKS_STOP = 1;
    }
    if_uart->mode = UART_MODE_OFF;

    /* The UARTE is stopped before it is disabled (6.34.7, page 518), and disabled while PSEL is written (6.34.8, page
     * 519), the UART as well (6.33.2, page 503) */
    def->reg->ENABLE = UARTE_ENABLE_ENABLE_Disabled << UARTE_ENABLE_ENABLE_Pos;
    def->reg->INTENCLR = UINT32_MAX;
    def->reg->SHORTS = 0;
    def->reg->PSEL.RTS = UINT32_MAX;
    def->reg->PSEL.CTS = UINT32_MAX;
    def->reg->PSEL.TXD = UINT32_MAX;
    def->reg->PSEL.RXD = UINT32_MAX;
    def->reg->EVENTS_RXDRDY = 0;
    def->reg->EVENTS_TXDRDY = 0;
    def->reg->EVENTS_ERROR = 0;
    def->reg->EVENTS_ENDTX = 0;
    def->reg->EVENTS_TXSTOPPED = 0;
    /* Writing a set bit clears it */
    def->reg->ERRORSRC = def->reg->ERRORSRC;
}

/**
 * Starts reception and, with tx, transmission on UART0
 */
static void uart_start_irq(
    uart_if_t *if_uart,
    uint32_t baudrate,
    bool tx)
{
    if (if_uart->irq.rx.mode.wake == SERIAL_RX_WAKE_IDLE) {
        UART_IDLE_TIMER->TASKS_STOP = 1;
        UART_IDLE_TIMER->TASKS_CLEAR = 1;
        UART_IDLE_TIMER->MODE = TIMER_MODE_MODE_Timer << TIMER_MODE_MODE_Pos;
        UART_IDLE_TIMER->BITMODE = TIMER_BITMODE_BITMODE_32Bit << TIMER_BITMODE_BITMODE_Pos;
        UART_IDLE_TIMER->PRESCALER = UART_IDLE_TIMER_PRESCALER;
        UART_IDLE_TIMER->CC[0] = UART_IDLE_BITS * 1000000 / baudrate + 1;
        UART_IDLE_TIMER->SHORTS = TIMER_SHORTS_COMPARE0_STOP_Msk;
        UART_IDLE_TIMER->EVENTS_COMPARE[0] = 0;
        UART_IDLE_TIMER->INTENSET = TIMER_INTENSET_COMPARE0_Msk;
        /* The priority of the UART, so neither handler interrupts the other */
        NVIC_ClearPendingIRQ(UART_IDLE_TIMER_IRQN);
        NVIC_SetPriority(UART_IDLE_TIMER_IRQN, UART_IRQ_PRIORITY);
        NVIC_EnableIRQ(UART_IDLE_TIMER_IRQN);
    }

    NRF_UART0->INTENSET = UART_INTENSET_RXDRDY_Msk | UART_INTENSET_TXDRDY_Msk;
    if_uart->mode = UART_MODE_IRQ;
    NRF_UART0->ENABLE = UART_ENABLE_ENABLE_Enabled << UART_ENABLE_ENABLE_Pos;
    NRF_UART0->TASKS_STARTRX = 1;
    if (tx) {
        NRF_UART0->TASKS_STARTTX = 1;
    }
}

int uart_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    const uart_def_t *def = uart_get_def(if_uart);
    const if_rs_t *rs_tx = &if_uart->header.header.rscs[UART_ARG_PIN_TX];
    const if_rs_t *rs_rx = &if_uart->header.header.rscs[UART_ARG_PIN_RX];
    NRF_GPIO_Type *tx_port;
    NRF_GPIO_Type *rx_port;
    uint32_t tx_mask;
    uint32_t rx_mask;
    bool tx_en = gpio_get_pin(rs_tx, &tx_port, &tx_mask) && config->tx_buf_size > 0;
    /* A module that only sends, such as stdout, has no buffer for the bytes on a connected RX pin */
    bool rx_en = gpio_get_pin(rs_rx, &rx_port, &rx_mask) && config->rx_buf_size > 0;
    uart_mode_t mode = rx_en ? UART_MODE_IRQ : tx_en ? UART_MODE_DMA : UART_MODE_OFF;
    uint32_t baudrate = uart_get_baudrate_value(config->baudrate, mode);
    uint8_t *rx_buf = if_uart->irq.rx.buf;
    uint16_t rx_buf_size = if_uart->irq.rx.size;

    if (baudrate == 0) {
        log_synced_println("[uart error]: Baud rate %lu out of range", (unsigned long) config->baudrate);
        return -1;
    }
    /* Before any register changes: a refused configure leaves the port as it is */
    if ((tx_en && uart_configure_buffer(&if_uart->tx_buf, &if_uart->tx_buf_size, config->tx_buf_size) != 0) ||
        (rx_en && uart_configure_buffer(&rx_buf, &rx_buf_size, config->rx_buf_size) != 0)) {
        return -1;
    }

    if (config->flags & (IF_SERIAL_INVERTED_TX | IF_SERIAL_INVERTED_RX)) {
        log_synced_println("[uart warning]: No inversion on nRF52, needs external inverter");
    }

    uart_stop(if_uart);
    if (mode == UART_MODE_OFF) {
        return 0;
    }

    if (tx_en) {
        /* The idle level is high, also while the port is disabled: the level before the output, so the pin has no low
         * pulse, which reads as a start bit */
        gpio_set_value(tx_port, tx_mask, true);
        gpio_configure_out(tx_port, tx_mask);
        def->reg->PSEL.TXD = gpio_get_psel(rs_tx);
    }
    if (rx_en) {
        serial_rx_mode_t rx_mode = {.wake = SERIAL_RX_WAKE_BYTE};

        if (config->flags & IF_SERIAL_HAS_FRAME_DELIMITER) {
            rx_mode.wake = SERIAL_RX_WAKE_DELIMITER;
            rx_mode.u.delimiter = config->frame_delimiter;
        } else if (config->flags & IF_SERIAL_WAKE_ON_IDLE) {
            rx_mode.wake = SERIAL_RX_WAKE_IDLE;
        }
        serial_rx_init(&if_uart->irq.rx, &rx_mode, rx_buf, rx_buf_size);
        /* The pull-up keeps an open line idle */
        gpio_configure_in(rx_port, rx_mask, GPIO_PIN_CNF_PULL_Pullup);
        def->reg->PSEL.RXD = gpio_get_psel(rs_rx);
    }
    def->reg->BAUDRATE = baudrate;
    def->reg->CONFIG = (UARTE_CONFIG_HWFC_Disabled << UARTE_CONFIG_HWFC_Pos) |
                       (UARTE_CONFIG_PARITY_Excluded << UARTE_CONFIG_PARITY_Pos) |
                       (UARTE_CONFIG_STOP_One << UARTE_CONFIG_STOP_Pos);

    NVIC_ClearPendingIRQ(def->irqn);
    NVIC_SetPriority(def->irqn, UART_IRQ_PRIORITY);
    NVIC_EnableIRQ(def->irqn);

    if (mode == UART_MODE_IRQ) {
        uart_start_irq(if_uart, config->baudrate, tx_en);
        if_uart->header.rx_read = uart_rx_read;
    } else {
        def->reg->TXD.PTR = (uint32_t) if_uart->tx_buf;
        def->reg->INTENSET = UARTE_INTENSET_ENDTX_Msk | UARTE_INTENSET_TXSTOPPED_Msk;
        if_uart->mode = UART_MODE_DMA;
        def->reg->ENABLE = UARTE_ENABLE_ENABLE_Enabled << UARTE_ENABLE_ENABLE_Pos;
    }
    if (tx_en) {
        if_uart->header.tx_write = uart_tx_write;
    }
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

        /* The caller can change buf after the return. The EasyDMA also does not read flash (6.34.1, page 515) */
        memcpy(if_uart->tx_buf, ((const uint8_t *) buf) + i, cur_bytes);
        if_uart->tx_busy = true;
        if (if_uart->mode == UART_MODE_IRQ) {
            if_uart->irq.tx_count = cur_bytes;
            if_uart->irq.tx_pos = 1;
            /* The handler takes over from this byte on */
            rtos_compiler_barrier();
            NRF_UART0->TXD = if_uart->tx_buf[0];
        } else {
            reg->TXD.MAXCNT = cur_bytes;
            /* The copy into tx_buf completes before the EasyDMA reads it */
            __DSB();
            reg->TASKS_STARTTX = 1;
        }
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
int uart_rx_read_null(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    rtos_delay(timeout);
    return 0;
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

    if_uart->irq.rx_task = rtos_task_current();
    /*
     * The interrupt handler notifies rx_task also while it does not wait, which ends its next wait at once. Returning
     * 0 then reads as a timeout to the caller, such as a signal loss to crsf
     */
    vTaskSetTimeOutState(&start);
    while (serial_rx_is_empty(&if_uart->irq.rx) && pdFALSE == xTaskCheckForTimeOut(&start, &left)) {
        rtos_task_notify_wait(RTOS_NOTIFY_RX, 0, NULL, left);
    }
    return serial_rx_get(&if_uart->irq.rx, dst, dst_size);
}

static inline void uart_irq_notify_rx(
    uart_if_t *if_uart)
{
    rtos_task_t *task = if_uart->irq.rx_task;

    if (task != NULL) {
        rtos_task_notify_from_isr(task, RTOS_NOTIFY_RX, 0);
    }
}

/* The last byte is on the wire */
static inline void uart_irq_tx_done(
    uart_if_t *if_uart)
{
    rtos_task_t *task;

    if_uart->tx_busy = false;
    task = if_uart->tx_task;
    if (task != NULL) {
        rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
    }
}

/*
 * A transmission ends in two steps. ENDTX tells that the EasyDMA is finished with the buffer (6.34.1, page 515).
 * TXSTOPPED, the answer to STOPTX, tells that the transmitter has stopped, so the last byte is on the wire; from then
 * on it also takes the least power (6.34.2, page 516).
 */
static inline void uart_irqhandler_dma(
    uart_if_t *if_uart,
    NRF_UARTE_Type *reg)
{
    if (reg->EVENTS_ENDTX != 0) {
        reg->EVENTS_ENDTX = 0;
        reg->TASKS_STOPTX = 1;
    }
    /* This read, and the one below, also lets the clear before it reach the NVIC (6.1.8, page 104) */
    if (reg->EVENTS_TXSTOPPED != 0) {
        reg->EVENTS_TXSTOPPED = 0;
        (void) reg->EVENTS_TXSTOPPED;
        uart_irq_tx_done(if_uart);
    }
}

/*
 * The receiver holds six bytes, so the handler can be late by about five byte times: 119 us at 421053 baud. RXDRDY is
 * cleared before RXD is read, once per event: the read moves the next byte to RXD, with a new event (6.33.5, page 504).
 */
static inline void uart_irqhandler_irq(
    uart_if_t *if_uart)
{
    bool received = false;
    bool wake = false;
    uint32_t errors;

    while (NRF_UART0->EVENTS_RXDRDY != 0) {
        NRF_UART0->EVENTS_RXDRDY = 0;
        (void) NRF_UART0->EVENTS_RXDRDY;
        if (serial_rx_is_full(&if_uart->irq.rx)) {
            fault_monitor_report(if_uart->rx_lost);
        }
        wake |= serial_rx_put(&if_uart->irq.rx, (uint8_t) NRF_UART0->RXD);
        received = true;
    }
    if (received) {
        if (if_uart->irq.rx.mode.wake == SERIAL_RX_WAKE_IDLE) {
            /* Starts the pause anew, also after the timer has stopped at its end */
            UART_IDLE_TIMER->TASKS_CLEAR = 1;
            UART_IDLE_TIMER->TASKS_START = 1;
        }
        errors = NRF_UART0->ERRORSRC;
        if (errors != 0) {
            NRF_UART0->ERRORSRC = errors;
        }
        /* One byte or more is lost */
        if (errors & UART_ERRORSRC_OVERRUN_Msk) {
            fault_monitor_report(if_uart->rx_lost);
        }
        if (errors & ~UART_ERRORSRC_OVERRUN_Msk) {
            if_uart->irq.rx_errors++;
        }
    }
    if (wake) {
        uart_irq_notify_rx(if_uart);
    }

    if (NRF_UART0->EVENTS_TXDRDY != 0) {
        NRF_UART0->EVENTS_TXDRDY = 0;
        (void) NRF_UART0->EVENTS_TXDRDY;
        if (if_uart->irq.tx_pos < if_uart->irq.tx_count) {
            NRF_UART0->TXD = if_uart->tx_buf[if_uart->irq.tx_pos++];
        } else {
            uart_irq_tx_done(if_uart);
        }
    }
}

void UART0_UARTE0_IRQHandler(
    void)
{
    uart_if_t *if_uart = uart_ifs[0];

    if (if_uart->mode == UART_MODE_IRQ) {
        uart_irqhandler_irq(if_uart);
    } else {
        uart_irqhandler_dma(if_uart, NRF_UARTE0);
    }
}

void UARTE1_IRQHandler(
    void)
{
    uart_irqhandler_dma(uart_ifs[1], NRF_UARTE1);
}

/* The line was idle since the last byte. A byte that came since then only makes the wake-up early */
void UART_IDLE_TIMER_IRQHandler(
    void)
{
    UART_IDLE_TIMER->EVENTS_COMPARE[0] = 0;
    (void) UART_IDLE_TIMER->EVENTS_COMPARE[0];
    uart_irq_notify_rx(uart_ifs[0]);
}
