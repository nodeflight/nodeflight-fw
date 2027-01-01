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

#include "stm32.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "target/stm32f/peripheral/uart.h"
#include "target/stm32f/resource/gpio.h"
#include "target/stm32f/resource/dma.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include <stddef.h>
#include <string.h>

#define UART_TX_DMA_IRQ_PRIORITY  11
#define UART_RX_CHAR_IRQ_PRIORITY 10

/*
 * Range of BRR with 16 samples per bit, which is the clock divided by the baud rate: 16 bits, and at least 16 on the F7
 * (RM0385 rev 9, 31.5.4, page 1026, and 31.8.4). On the F4 the low 4 bits are the fraction, so 16 is a divider of 1
 * (RM0090 rev 23, 30.3.4, page 973, and 30.6.3)
 */
#define UART_BRR_MIN 16
#define UART_BRR_MAX 0xffff

/*
 * The USART of the F7 has the registers ISR, ICR, RDR and TDR, and inverts the TX and RX levels (TXINV, RXINV). The
 * USART of the F4 has SR and DR, and no inversion (RM0090 rev 23, 30.6, pages 1002-1013; RM0383 rev 4, 19.6,
 * page 544; RM0390 rev 9, 25.6, page 814). uart_configure() of the F4 logs a warning for inverted levels and
 * configures normal levels.
 */
#if defined(USART_ICR_ORECF)
#define UART_FLAG_RXNE         LL_USART_ISR_RXNE
#define UART_FLAG_TXE          LL_USART_ISR_TXE
#define UART_FLAG_IDLE         LL_USART_ISR_IDLE
#define UART_FLAG_ORE          LL_USART_ISR_ORE
#define UART_TX_DATA_ADDR(reg) LL_USART_DMA_GetRegAddr(reg, LL_USART_DMA_REG_DATA_TRANSMIT)
#else
#define UART_FLAG_RXNE         LL_USART_SR_RXNE
#define UART_FLAG_TXE          LL_USART_SR_TXE
#define UART_FLAG_IDLE         LL_USART_SR_IDLE
#define UART_FLAG_ORE          LL_USART_SR_ORE
#define UART_TX_DATA_ADDR(reg) LL_USART_DMA_GetRegAddr(reg)
#endif

static int uart_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config);

static int uart_tx_write_null(
    if_serial_t *iface,
    const void *buf,
    int bytes);

static int uart_tx_write_dma(
    if_serial_t *iface,
    const void *buf,
    int bytes);

static int uart_tx_write_irq(
    if_serial_t *iface,
    const void *buf,
    int bytes);

static void uart_tx_wait_done_null(
    if_serial_t *iface,
    rtos_tick_t timeout);

static void uart_tx_wait_done_dma(
    if_serial_t *iface,
    rtos_tick_t timeout);

static void uart_tx_wait_done_irq(
    if_serial_t *iface,
    rtos_tick_t timeout);

static int uart_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout);

static void uart_tx_dma_end_irq(
    const dma_stream_def_t *def,
    void *storage);

static void uart_irqhandler(uart_if_t *if_uart);

static uart_if_t *uart_ifs[PERIPHERAL_INDEX_UART_UNITS] = {0};

int uart_init(
    if_header_t *iface)
{
    uart_if_t *if_uart = (uart_if_t *) iface;

    if_uart->header.configure = uart_configure;
    if_uart->header.tx_write = uart_tx_write_null;
    if_uart->header.tx_wait_done = uart_tx_wait_done_null;
    if_uart->header.rx_read = uart_rx_read;

    if_uart->def = *((const uart_def_t *) if_uart->header.header.peripheral->storage);
    if_uart->tx_buf = NULL;
    if_uart->rx_buf = NULL;

    if_uart->rx_lost = fault_monitor_register("serial.lost", iface->peripheral->tag);
    if (if_uart->rx_lost == NULL) {
        return -1;
    }

    uart_ifs[if_uart->def.id] = if_uart;
    return 0;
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
 * Checks that the divider of the port reaches a baud rate. LL_USART_Init() writes the low 16 bits of any divider and
 * succeeds
 */
static bool uart_has_baudrate(
    const USART_TypeDef *reg,
    uint32_t baudrate)
{
    LL_RCC_ClocksTypeDef clocks;
    uint32_t clock;
    uint32_t brr;

    if (baudrate == 0) {
        return false;
    }
    /* Each port runs on the clock of its bus, on the F7 by platform_clock_config() */
    LL_RCC_GetSystemClocksFreq(&clocks);
    clock = ((uint32_t) reg >= APB2PERIPH_BASE) ? clocks.PCLK2_Frequency : clocks.PCLK1_Frequency;
    brr = (clock + baudrate / 2) / baudrate;
    return brr >= UART_BRR_MIN && brr <= UART_BRR_MAX;
}

int uart_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    if_rs_t *rscs = if_uart->header.header.rscs;
    /* Size 0 is a direction that is not used: a module that only sends, such as stdout, has no buffer for the bytes on
     * a connected RX pin */
    bool tx_en = !if_rs_is_none(&rscs[UART_ARG_PIN_TX]) && config->tx_buf_size > 0;
    bool rx_en = !if_rs_is_none(&rscs[UART_ARG_PIN_RX]) && config->rx_buf_size > 0;

    /* Before any register changes: a refused configure leaves the port as it is */
    if (!uart_has_baudrate(if_uart->def.reg, config->baudrate)) {
        log_synced_println("[uart error]: Baud rate %lu out of range", (unsigned long) config->baudrate);
        return -1;
    }
    /* The ring of the interrupt keeps one slot free, so a write to a ring of size 1 never ends; DMA has no ring */
    if (tx_en && config->tx_buf_size == 1 && dma_get(&rscs[UART_ARG_DMA_TX]) == NULL) {
        log_synced_println("[uart error]: TX buffer size 1, minimum 2");
        return -1;
    }
    if ((tx_en && uart_configure_buffer(&if_uart->tx_buf, &if_uart->tx_buf_size, config->tx_buf_size) != 0) ||
        (rx_en && uart_configure_buffer(&if_uart->rx_buf, &if_uart->rx_buf_size, config->rx_buf_size) != 0)) {
        return -1;
    }
    if_uart->config = *config;

#if !defined(USART_CR2_TXINV)
    if (config->flags & (IF_SERIAL_INVERTED_TX | IF_SERIAL_INVERTED_RX)) {
        log_synced_println("[uart warning]: No inversion on F4, needs external inverter");
    }
#endif

    /* LL_USART_Init() changes nothing on an enabled port, as after an earlier configure */
    LL_USART_Disable(if_uart->def.reg);
    LL_USART_Init(
        if_uart->def.reg,
        &(LL_USART_InitTypeDef) {
            .BaudRate = config->baudrate,
            .DataWidth = LL_USART_DATAWIDTH_8B,
            .StopBits = LL_USART_STOPBITS_1,
            .Parity = LL_USART_PARITY_NONE,
            .TransferDirection =
                ((tx_en && rx_en)    ? LL_USART_DIRECTION_TX_RX
                 : (tx_en && !rx_en) ? LL_USART_DIRECTION_TX
                 : (!tx_en && rx_en) ? LL_USART_DIRECTION_RX
                                     : LL_USART_DIRECTION_NONE),
            .HardwareFlowControl = LL_USART_HWCONTROL_NONE,
            .OverSampling = LL_USART_OVERSAMPLING_16,
        });
    LL_USART_ConfigAsyncMode(if_uart->def.reg);

    /* TX */
    if (tx_en) {
        const dma_stream_def_t *tx_dma = dma_get(&rscs[UART_ARG_DMA_TX]);

        gpio_configure_alternative(&rscs[UART_ARG_PIN_TX], LL_GPIO_PULL_NO);

#if defined(USART_CR2_TXINV)
        LL_USART_SetTXPinLevel(
            if_uart->def.reg,
            (config->flags & IF_SERIAL_INVERTED_TX) ? LL_USART_TXPIN_LEVEL_INVERTED : LL_USART_TXPIN_LEVEL_STANDARD);
#endif
        if (tx_dma != NULL) {
            /* DMA based transmission */
            if_uart->tx.dma = tx_dma;
            LL_DMA_Init(
                tx_dma->reg,
                tx_dma->stream,
                &(LL_DMA_InitTypeDef) {
                    .PeriphOrM2MSrcAddress = UART_TX_DATA_ADDR(if_uart->def.reg),
                    .MemoryOrM2MDstAddress = (uint32_t) if_uart->tx_buf,
                    .Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH,
                    .Mode = LL_DMA_MODE_NORMAL,
                    .PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT,
                    .MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT,
                    .PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE,
                    .MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE,
                    .NbData = 0,
                    .Channel = rscs[UART_ARG_DMA_TX].opt->attr << DMA_SxCR_CHSEL_Pos,
                    .Priority = LL_DMA_PRIORITY_MEDIUM,
                    .FIFOMode = LL_DMA_FIFOMODE_ENABLE,
                    .FIFOThreshold = LL_DMA_FIFOTHRESHOLD_1_2,
                    .MemBurst = LL_DMA_MBURST_SINGLE,
                    .PeriphBurst = LL_DMA_PBURST_SINGLE,
                });

            dma_enable_irq(tx_dma, UART_TX_DMA_IRQ_PRIORITY, if_uart);
            dma_set_transfer_complete_cb(tx_dma, uart_tx_dma_end_irq);
            dma_set_transfer_error_cb(tx_dma, uart_tx_dma_end_irq);
            LL_USART_EnableDMAReq_TX(if_uart->def.reg);

            if_uart->header.tx_write = uart_tx_write_dma;
            if_uart->header.tx_wait_done = uart_tx_wait_done_dma;
        } else {
            /* Interrupt based transmission */
            if_uart->tx.ring.head = 0;
            if_uart->tx.ring.tail = 0;

            if_uart->header.tx_write = uart_tx_write_irq;
            if_uart->header.tx_wait_done = uart_tx_wait_done_irq;
        }
    } else {
        /* An earlier configure can have used the direction */
        if_uart->header.tx_write = uart_tx_write_null;
        if_uart->header.tx_wait_done = uart_tx_wait_done_null;
    }

    /* RX */
    if (rx_en) {
        if_uart->rx_dma = dma_get(&rscs[UART_ARG_DMA_RX]);
        if_uart->rx_buf_head = 0;
        if_uart->rx_buf_tail = 0;

        gpio_configure_alternative(&rscs[UART_ARG_PIN_RX], LL_GPIO_PULL_NO);

#if defined(USART_CR2_RXINV)
        LL_USART_SetRXPinLevel(
            if_uart->def.reg,
            (config->flags & IF_SERIAL_INVERTED_RX) ? LL_USART_RXPIN_LEVEL_INVERTED : LL_USART_RXPIN_LEVEL_STANDARD);
#endif
        LL_USART_EnableIT_RXNE(if_uart->def.reg);
        if (config->flags & IF_SERIAL_WAKE_ON_IDLE) {
            LL_USART_EnableIT_IDLE(if_uart->def.reg);
        }
    }

    NVIC_ClearPendingIRQ(if_uart->def.IRQn);
    NVIC_SetPriority(if_uart->def.IRQn, UART_RX_CHAR_IRQ_PRIORITY);
    NVIC_EnableIRQ(if_uart->def.IRQn);

    LL_USART_Enable(if_uart->def.reg);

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

int uart_tx_write_dma(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    int i;
    uart_if_t *if_uart = (uart_if_t *) iface;
    const dma_stream_def_t *dma = if_uart->tx.dma;

    /*
     * Set before the first check of the stream, so the end of a transfer between a check and the wait notifies. A
     * wake-up by another driver of the task finds the stream still enabled and waits again
     */
    if_uart->tx_task = rtos_task_current();
    for (i = 0; i < bytes; i += if_uart->tx_buf_size) {
        int cur_bytes = bytes - i;
        if (cur_bytes > if_uart->tx_buf_size) {
            cur_bytes = if_uart->tx_buf_size;
        }
        /* The buffer is in use until the previous transfer ends */
        while (LL_DMA_IsEnabledStream(dma->reg, dma->stream)) {
            rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, RTOS_WAIT_FOREVER);
        }
        memcpy(if_uart->tx_buf, ((const uint8_t *) buf) + i, cur_bytes);
        LL_DMA_SetDataLength(dma->reg, dma->stream, cur_bytes);
        /*
         * Clear TC before the stream starts: TC then stays clear until the last byte is out (RM0090 rev 23, page 996;
         * RM0385 rev 9, page 1046). Cleared after, it can erase the TC of a short transfer
         */
        LL_USART_ClearFlag_TC(if_uart->def.reg);
        /* The copy into tx_buf completes before the stream reads it, as in spi_transfer_dma() */
        __DSB();
        LL_DMA_EnableStream(dma->reg, dma->stream);
    }
    if_uart->tx_task = NULL;

    return bytes;
}

int uart_tx_write_irq(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    const uint8_t *ptr = buf;
    int left = bytes;
    while (left > 0) {
        /* Buffer tail to have control to volatile memory access */
        uint16_t tail = if_uart->tx.ring.tail;
        uint16_t next = (tail + 1) % if_uart->tx_buf_size;
        /* One slot stays free, so head == tail means empty only */
        if (next == if_uart->tx.ring.head) {
            /* Full. Set before the check in the loop, so space freed after the check notifies */
            if_uart->tx_task = rtos_task_current();
            LL_USART_EnableIT_TXE(if_uart->def.reg);
            while (next == if_uart->tx.ring.head) {
                rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, RTOS_WAIT_FOREVER);
            }
            if_uart->tx_task = NULL;
        }
        if_uart->tx_buf[tail] = *ptr;
        /* The interrupt handler reads tx_buf after it sees the new tail; the cores are single, so a compiler barrier
         * suffices */
        rtos_compiler_barrier();
        if_uart->tx.ring.tail = next;

        ptr++;
        left--;
    }
    if (bytes > 0) {
        LL_USART_EnableIT_TXE(if_uart->def.reg);
    }
    return bytes;
}

/* TX disabled: nothing to drain */
void uart_tx_wait_done_null(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
}

/**
 * Waits for TC, and in IRQ mode (ring true) for an empty ring too, at most timeout
 */
static inline void uart_tx_wait_tc(
    uart_if_t *if_uart,
    bool ring,
    rtos_tick_t timeout)
{
    USART_TypeDef *reg = if_uart->def.reg;
    rtos_tick_t left = timeout;
    TimeOut_t start;
    if_uart->tx_task = rtos_task_current();

    /*
     * TC of the previous transmission stays set until the interrupt handler writes the next byte, so in IRQ mode the
     * ring must be empty too; in DMA mode the writer clears TC before it starts the stream. TCIE is enabled after
     * tx_task is set and after the check: a TC set in between raises the interrupt at once. Only the handler disables
     * TCIE, at TC, also after a timeout
     */
    vTaskSetTimeOutState(&start);
    while (!((!ring || if_uart->tx.ring.head == if_uart->tx.ring.tail) && LL_USART_IsActiveFlag_TC(reg)) &&
           pdFALSE == xTaskCheckForTimeOut(&start, &left)) {
        LL_USART_EnableIT_TC(reg);
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, left);
    }
    if_uart->tx_task = NULL;
}

void uart_tx_wait_done_dma(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    uart_tx_wait_tc((uart_if_t *) iface, false, timeout);
}

void uart_tx_wait_done_irq(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    uart_tx_wait_tc((uart_if_t *) iface, true, timeout);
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
     * 0 then reads as a timeout to the caller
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
        tail = (tail + 1) % if_uart->rx_buf_size;
        /* Store each byte, so the interrupt handler sees the space at once */
        if_uart->rx_buf_tail = tail;
        if ((if_uart->config.flags & IF_SERIAL_HAS_FRAME_DELIMITER) && c == if_uart->config.frame_delimiter) {
            break;
        }
    }
    return out_size;
}

/*
 * Called at TCIF and TEIF. The hardware has cleared EN at both (RM0090 rev 23, page 333; RM0385 rev 9, page 253): a
 * disable here would stop a transfer that the writer started after it saw EN cleared
 */
void uart_tx_dma_end_irq(
    const dma_stream_def_t *def,
    void *storage)
{
    uart_if_t *if_uart = storage;
    rtos_task_t *task = if_uart->tx_task;

    if (task != NULL) {
        rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
    }
}

void uart_irqhandler(
    uart_if_t *if_uart)
{
#if defined(USART_ICR_ORECF)
    uint32_t isr = if_uart->def.reg->ISR;
    /* TC stays set for uart_tx_wait_tc(); writing TDR clears it (RM0385 rev 9, page 1069) */
    if_uart->def.reg->ICR = isr & ~USART_ICR_TCCF;
#else
    /* Reading DR after SR clears RXNE and the error flags; writing DR clears TXE */
    uint32_t isr = if_uart->def.reg->SR;
#endif
    /* One byte or more is lost. The byte in the data register, if RXNE is set, is an older one and valid */
    if (isr & UART_FLAG_ORE) {
        fault_monitor_report(if_uart->rx_lost);
#if !defined(USART_ICR_ORECF)
        /*
         * A byte that completes while the handler reads the one before sets ORE without RXNE (RM0090 rev 23, 30.3.3,
         * page 970). Only a read of DR clears ORE, which else raises the interrupt again without end
         */
        if (!(isr & UART_FLAG_RXNE)) {
            (void) LL_USART_ReceiveData8(if_uart->def.reg);
        }
#endif
    }
    if (isr & UART_FLAG_RXNE) {
        bool should_wakeup;
        /* Read byte */
        uint8_t rx_byte = LL_USART_ReceiveData8(if_uart->def.reg);
        uint16_t head = if_uart->rx_buf_head;
        uint16_t next = (head + 1) % if_uart->rx_buf_size;

        /* Enqueue byte; on a full ring keep the older bytes, which the reader has not consumed yet */
        if (next != if_uart->rx_buf_tail) {
            if_uart->rx_buf[head] = rx_byte;
            rtos_compiler_barrier();
            if_uart->rx_buf_head = next;
        } else {
            fault_monitor_report(if_uart->rx_lost);
        }

        /* Wakeup process if necessary */
        should_wakeup = !(if_uart->config.flags & (IF_SERIAL_HAS_FRAME_DELIMITER | IF_SERIAL_WAKE_ON_IDLE));
        if (if_uart->config.flags & IF_SERIAL_HAS_FRAME_DELIMITER) {
            should_wakeup = (rx_byte == if_uart->config.frame_delimiter);
        }
        if (!should_wakeup) {
            uint16_t remain = (if_uart->rx_buf_tail - if_uart->rx_buf_head + if_uart->rx_buf_size) %
                              if_uart->rx_buf_size;
            should_wakeup = remain < (if_uart->rx_buf_size / 4); /* If more than close to full, wakeup anyway */
        }
        if (should_wakeup && if_uart->rx_task != NULL) {
            rtos_task_notify_from_isr(if_uart->rx_task, RTOS_NOTIFY_RX, 0);
        }
    }
    /* After the RXNE branch, so the reader finds the last byte too */
    if ((isr & UART_FLAG_IDLE) && (if_uart->config.flags & IF_SERIAL_WAKE_ON_IDLE)) {
#if !defined(USART_ICR_ORECF)
        /*
         * Reading DR after SR clears IDLE (RM0090 rev 23, 30.6.1, page 1003); the branches above have done so if they
         * ran. A byte that completes between the two reads is lost: the handler would have to run one byte time after
         * IDLE
         */
        if (!(isr & (UART_FLAG_RXNE | UART_FLAG_ORE))) {
            (void) LL_USART_ReceiveData8(if_uart->def.reg);
        }
#endif
        if (if_uart->rx_task != NULL) {
            rtos_task_notify_from_isr(if_uart->rx_task, RTOS_NOTIFY_RX, 0);
        }
    }
    if (isr & UART_FLAG_TXE && LL_USART_IsEnabledIT_TXE(if_uart->def.reg)) {
        uint16_t head = if_uart->tx.ring.head;
        uint16_t tail = if_uart->tx.ring.tail;
        /* The writer enables TXEIE after its last byte, which this handler may have sent already */
        if (head != tail) {
            /*
             * The F4 documents the TC clear by a DR write only after an SR read (RM0090 rev 23, page 1003), and the
             * RX branch reads DR in between. A stale TC would end uart_tx_wait_tc() before this byte is out
             */
            LL_USART_ClearFlag_TC(if_uart->def.reg);
            rtos_compiler_barrier();
            uint8_t byte = if_uart->tx_buf[head];
            rtos_compiler_barrier();
            LL_USART_TransmitData8(if_uart->def.reg, byte);
            head = (head + 1) % if_uart->tx_buf_size;
            if_uart->tx.ring.head = head;
        }
        if (head == tail) {
            /* Buffer empty. Plain read-modify-write, as for TCIE below: the task side retries its LDREX/STREX */
            CLEAR_BIT(if_uart->def.reg->CR1, USART_CR1_TXEIE);
        }
        /*
         * A writer waits on a full ring, and the fill drops by one per byte sent: notifying once at half the capacity
         * wakes it once per refill and leaves half a ring to send meanwhile. A waiting uart_tx_wait_tc() wakes once
         * more, and waits again
         */
        rtos_task_t *task = if_uart->tx_task;
        if (task != NULL) {
            uint16_t used = (tail >= head) ? tail - head : tail + if_uart->tx_buf_size - head;
            if (used == (if_uart->tx_buf_size - 1) / 2) {
                rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
            }
        }
    }
    /* Read TC again: the TXE branch above clears it */
    if (LL_USART_IsEnabledIT_TC(if_uart->def.reg) && LL_USART_IsActiveFlag_TC(if_uart->def.reg)) {
        /* Plain read-modify-write: exception entry makes the LDREX/STREX of the task side retry */
        CLEAR_BIT(if_uart->def.reg->CR1, USART_CR1_TCIE);
        if (if_uart->tx_task != NULL) {
            rtos_task_notify_from_isr(if_uart->tx_task, RTOS_NOTIFY_DRIVER, 0);
        }
    }
}

/* *INDENT-OFF* */
#ifdef USART1
void USART1_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[0]);
}
#endif
#ifdef USART2
void USART2_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[1]);
}
#endif
#ifdef USART3
void USART3_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[2]);
}
#endif
#ifdef UART4
void UART4_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[3]);
}
#endif
#ifdef UART5
void UART5_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[4]);
}
#endif
#ifdef USART6
void USART6_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[5]);
}
#endif
#ifdef UART7
void UART7_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[6]);
}
#endif
#ifdef UART8
void UART8_IRQHandler(
    void)
{
    uart_irqhandler(uart_ifs[7]);
}
#endif
/* *INDENT-ON* */
