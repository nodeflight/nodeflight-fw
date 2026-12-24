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
#include "lib/strops.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "platform/stm32/peripheral/uart.h"
#include "platform/stm32/resource/gpio.h"
#include "platform/stm32/resource/dma.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include <stddef.h>
#include <string.h>

#define UART_TX_DMA_IRQ_PRIORITY 11
#define UART_RX_CHAR_IRQ_PRIORITY 10

/*
 * The USART of the F7 has the registers ISR, ICR, RDR and TDR, and inverts the TX and RX levels (TXINV, RXINV). The
 * USART of the F4 has SR and DR, and no inversion (RM0090 rev 23, 30.6, pages 1002-1013; RM0383 rev 4, 19.6,
 * page 544; RM0390 rev 9, 25.6, page 814). uart_configure() of the F4 logs a warning for inverted levels and
 * configures normal levels.
 */
#if defined(USART_ICR_ORECF)
#define UART_FLAG_RXNE LL_USART_ISR_RXNE
#define UART_FLAG_TXE LL_USART_ISR_TXE
#define UART_TX_DATA_ADDR(reg) LL_USART_DMA_GetRegAddr(reg, LL_USART_DMA_REG_DATA_TRANSMIT)
#else
#define UART_FLAG_RXNE LL_USART_SR_RXNE
#define UART_FLAG_TXE LL_USART_SR_TXE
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

static void uart_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout);

static int uart_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout);

static void uart_tx_tc_irq(
    const dma_stream_def_t *def,
    void *storage);

static void uart_irqhandler(
    uart_if_t *if_uart);

static uart_if_t *uart_ifs[PERIPHERAL_INDEX_UART_UNITS] = {
    0
};

int uart_init(
    if_header_t *iface)
{
    uart_if_t *if_uart = (uart_if_t *) iface;

    if_uart->header.configure = uart_configure;
    if_uart->header.tx_write = uart_tx_write_null;
    if_uart->header.tx_wait_done = uart_tx_wait_done;
    if_uart->header.rx_read = uart_rx_read;

    if_uart->def = *((const uart_def_t *) if_uart->header.header.peripheral->storage);

    if (uart_ifs[if_uart->def.id] != NULL) {
        /* Already created - error */
        return -1;
    }

    uart_ifs[if_uart->def.id] = if_uart;
    return 0;
}

int uart_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    if_rs_t *rscs = if_uart->header.header.rscs;
    if_uart->config = *config;

#if !defined(USART_CR2_TXINV)
    if (config->flags & (IF_SERIAL_INVERTED_TX | IF_SERIAL_INVERTED_RX)) {
        log_println("[uart warning]: No inversion on F4, needs external inverter");
    }
#endif

    bool tx_en = rscs[UART_ARG_PIN_TX].decl->ref != GPIO_ID_NONE;
    bool rx_en = rscs[UART_ARG_PIN_RX].decl->ref != GPIO_ID_NONE;

    LL_USART_Init(if_uart->def.reg, &(LL_USART_InitTypeDef) {
        .BaudRate = config->baudrate,
        .DataWidth = LL_USART_DATAWIDTH_8B,
        .StopBits = LL_USART_STOPBITS_1,
        .Parity = LL_USART_PARITY_NONE,
        .TransferDirection = (
            (tx_en && rx_en) ? LL_USART_DIRECTION_TX_RX
            : (tx_en && !rx_en) ? LL_USART_DIRECTION_TX
            : (!tx_en && rx_en) ? LL_USART_DIRECTION_RX
            : LL_USART_DIRECTION_NONE
            ),
        .HardwareFlowControl = LL_USART_HWCONTROL_NONE,
        .OverSampling = LL_USART_OVERSAMPLING_16
    });
    LL_USART_ConfigAsyncMode(if_uart->def.reg);

    /* TX */
    if (tx_en) {
        if_uart->tx_dma = dma_get(rscs[UART_ARG_DMA_TX].decl->ref);
        if_uart->tx_buf = rtos_malloc(config->tx_buf_size);
        if_uart->tx_buf_size = config->tx_buf_size;
        if_uart->tx_buf_head = 0;
        if_uart->tx_buf_tail = 0;

        gpio_configure_alternative(&rscs[UART_ARG_PIN_TX], LL_GPIO_PULL_NO);

#if defined(USART_CR2_TXINV)
        LL_USART_SetTXPinLevel(if_uart->def.reg,
            (config->flags & IF_SERIAL_INVERTED_TX)
            ? LL_USART_TXPIN_LEVEL_INVERTED
            : LL_USART_TXPIN_LEVEL_STANDARD
        );
#endif
        if (if_uart->tx_dma != NULL) {
            /* DMA based transmission */
            LL_DMA_Init(if_uart->tx_dma->reg, if_uart->tx_dma->stream, &(LL_DMA_InitTypeDef) {
                .PeriphOrM2MSrcAddress = UART_TX_DATA_ADDR(if_uart->def.reg),
                .MemoryOrM2MDstAddress = (uint32_t) if_uart->tx_buf,
                .Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH,
                .Mode = LL_DMA_MODE_NORMAL, // LL_DMA_MODE_CIRCULAR,
                .PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT,
                .MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT,
                .PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE,
                .MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE,
                .NbData = 0,
                .Channel = rscs[UART_ARG_DMA_TX].inst->attr << DMA_SxCR_CHSEL_Pos,
                .Priority = LL_DMA_PRIORITY_MEDIUM,
                .FIFOMode = LL_DMA_FIFOMODE_ENABLE,
                .FIFOThreshold = LL_DMA_FIFOTHRESHOLD_1_2,
                .MemBurst = LL_DMA_MBURST_SINGLE,
                .PeriphBurst = LL_DMA_PBURST_SINGLE
            });

            dma_enable_irq(if_uart->tx_dma, UART_TX_DMA_IRQ_PRIORITY, if_uart);
            dma_set_transfer_complete_cb(if_uart->tx_dma, uart_tx_tc_irq);
            LL_USART_EnableDMAReq_TX(if_uart->def.reg);

            if_uart->header.tx_write = uart_tx_write_dma;
        } else {
            /* Interrupt based transmission */
            if_uart->tx_buf_head = 0;
            if_uart->tx_buf_tail = 0;

            if_uart->header.tx_write = uart_tx_write_irq;
        }
    }

    /* RX */
    if (rx_en) {
        if_uart->rx_dma = dma_get(rscs[UART_ARG_DMA_RX].decl->ref);
        if_uart->rx_buf = rtos_malloc(config->rx_buf_size);
        if_uart->rx_buf_size = config->rx_buf_size;
        if_uart->rx_buf_head = 0;
        if_uart->rx_buf_tail = 0;

        gpio_configure_alternative(&rscs[UART_ARG_PIN_RX], LL_GPIO_PULL_NO);

#if defined(USART_CR2_RXINV)
        LL_USART_SetRXPinLevel(if_uart->def.reg,
            (config->flags & IF_SERIAL_INVERTED_RX)
            ? LL_USART_RXPIN_LEVEL_INVERTED
            : LL_USART_RXPIN_LEVEL_STANDARD
        );
#endif
        LL_USART_EnableIT_RXNE(if_uart->def.reg);
    }

    NVIC_ClearPendingIRQ(if_uart->def.IRQn);
    NVIC_EnableIRQ(if_uart->def.IRQn);
    NVIC_SetPriority(if_uart->def.IRQn, UART_RX_CHAR_IRQ_PRIORITY);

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

    for (i = 0; i < bytes; i += if_uart->tx_buf_size) {
        int cur_bytes = bytes - i;
        if (cur_bytes > if_uart->tx_buf_size) {
            cur_bytes = if_uart->tx_buf_size;
        }
        /* Block if already transmitting */
        while (LL_DMA_IsEnabledStream(if_uart->tx_dma->reg, if_uart->tx_dma->stream)) {
            /* TODO: yield */
        }
        memcpy(if_uart->tx_buf, ((const uint8_t *) buf) + i, cur_bytes);
        LL_DMA_SetDataLength(if_uart->tx_dma->reg, if_uart->tx_dma->stream, cur_bytes);
        /*
         * Clear TC before the stream starts: TC then stays clear until the last byte is out (RM0090 rev 23, page 996;
         * RM0385 rev 9, page 1046). Cleared after, it can erase the TC of a short transfer
         */
        LL_USART_ClearFlag_TC(if_uart->def.reg);
        LL_DMA_EnableStream(if_uart->tx_dma->reg, if_uart->tx_dma->stream);
    }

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
    bool enable_tx = false;
    while (left > 0) {
        /* Buffer tail to have control to volatile memory access */
        uint16_t tail = if_uart->tx_buf_tail;
        if_uart->tx_buf[tail] = *ptr;
        tail = (tail + 1) % if_uart->tx_buf_size;
        if_uart->tx_buf_tail = tail;
        enable_tx = true;
        while (tail == if_uart->tx_buf_head) {
            LL_USART_EnableIT_TXE(if_uart->def.reg);
            enable_tx = false;
            /* TODO: buffer full, yield */
        }

        ptr++;
        left--;
    }
    if (enable_tx) {
        LL_USART_EnableIT_TXE(if_uart->def.reg);
    }
    return bytes;
}

void uart_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    uart_if_t *if_uart = (uart_if_t *) iface;
    USART_TypeDef *reg = if_uart->def.reg;
    rtos_tick_t left = timeout;
    TimeOut_t start;
    if_uart->tx_task = rtos_task_current();

    /*
     * TC of the previous transmission stays set until the interrupt handler writes the next byte, so the IRQ mode
     * buffer must be empty too; in DMA mode it always is. TCIE is enabled after tx_task is set and after the check:
     * a TC set in between raises the interrupt at once. Only the handler disables TCIE, at TC, also after a timeout
     */
    vTaskSetTimeOutState(&start);
    while (!(if_uart->tx_buf_head == if_uart->tx_buf_tail && LL_USART_IsActiveFlag_TC(reg))
        && pdFALSE == xTaskCheckForTimeOut(&start, &left)) {
        LL_USART_EnableIT_TC(reg);
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, left);
    }
    if_uart->tx_task = NULL;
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
    while (if_uart->rx_buf_tail != if_uart->rx_buf_head && out_size < dst_size) {
        uint8_t c = if_uart->rx_buf[if_uart->rx_buf_tail];
        dst[out_size++] = c;
        if_uart->rx_buf_tail = (if_uart->rx_buf_tail + 1) % if_uart->rx_buf_size;
        if ((if_uart->config.flags & IF_SERIAL_HAS_FRAME_DELIMITER) && c == if_uart->config.frame_delimiter) {
            break;
        }
    }
    return out_size;
}

void uart_tx_tc_irq(
    const dma_stream_def_t *def,
    void *storage)
{
    LL_DMA_DisableStream(def->reg, def->stream);
}

void uart_irqhandler(
    uart_if_t *if_uart)
{
#if defined(USART_ICR_ORECF)
    uint32_t isr = if_uart->def.reg->ISR;
    /* TC stays set for uart_tx_wait_done(); writing TDR clears it (RM0385 rev 9, page 1069) */
    if_uart->def.reg->ICR = isr & ~USART_ICR_TCCF;
#else
    /* Reading DR after SR clears RXNE and the error flags; writing DR clears TXE */
    uint32_t isr = if_uart->def.reg->SR;
#endif
    if (isr & UART_FLAG_RXNE) {
        bool should_wakeup;
        /* Read byte */
        uint8_t rx_byte = LL_USART_ReceiveData8(if_uart->def.reg);

        /* Enqueue byte */
        if_uart->rx_buf[if_uart->rx_buf_head] = rx_byte;
        if_uart->rx_buf_head = (if_uart->rx_buf_head + 1) % if_uart->rx_buf_size;

        /* Wakeup process if necessary */
        should_wakeup = !(if_uart->config.flags & IF_SERIAL_HAS_FRAME_DELIMITER);
        if (!should_wakeup) {
            should_wakeup = (rx_byte == if_uart->config.frame_delimiter);
        }
        if (!should_wakeup) {
            uint16_t remain =
                (if_uart->rx_buf_tail - if_uart->rx_buf_head + if_uart->rx_buf_size) % if_uart->rx_buf_size;
            should_wakeup = remain < (if_uart->rx_buf_size / 4); /* If more than close to full, wakeup anyway */
        }
        if (should_wakeup && if_uart->rx_task != NULL) {
            rtos_task_notify_from_isr(if_uart->rx_task, RTOS_NOTIFY_RX, 0);
        }
    }
    if (isr & UART_FLAG_TXE && LL_USART_IsEnabledIT_TXE(if_uart->def.reg)) {
        /* Should not be possible to get here if no data is available */
        uint16_t head = if_uart->tx_buf_head;
        /*
         * The F4 documents the TC clear by a DR write only after an SR read (RM0090 rev 23, page 1003), and the RX
         * branch reads DR in between. A stale TC would end uart_tx_wait_done() before this byte is out
         */
        LL_USART_ClearFlag_TC(if_uart->def.reg);
        LL_USART_TransmitData8(if_uart->def.reg, if_uart->tx_buf[head]);
        head = (head + 1) % if_uart->tx_buf_size;
        if_uart->tx_buf_head = head;
        if (head == if_uart->tx_buf_tail) {
            /* Buffer empty */
            LL_USART_DisableIT_TXE(if_uart->def.reg);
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
void USART1_IRQHandler(void) { uart_irqhandler(uart_ifs[0]); }
#endif
#ifdef USART2
void USART2_IRQHandler(void) { uart_irqhandler(uart_ifs[1]); }
#endif
#ifdef USART3
void USART3_IRQHandler(void) { uart_irqhandler(uart_ifs[2]); }
#endif
#ifdef UART4
void UART4_IRQHandler(void)  { uart_irqhandler(uart_ifs[3]); }
#endif
#ifdef UART5
void UART5_IRQHandler(void)  { uart_irqhandler(uart_ifs[4]); }
#endif
#ifdef USART6
void USART6_IRQHandler(void) { uart_irqhandler(uart_ifs[5]); }
#endif
#ifdef UART7
void UART7_IRQHandler(void)  { uart_irqhandler(uart_ifs[6]); }
#endif
#ifdef UART8
void UART8_IRQHandler(void)  { uart_irqhandler(uart_ifs[7]); }
#endif
/* *INDENT-ON* */
