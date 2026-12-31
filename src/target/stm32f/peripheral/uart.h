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

#pragma once

#include "core/fault_monitor.h"
#include "core/interface_types.h"
#include "target/stm32f/peripheral/uart_md.h"
#include "target/stm32f/resource/dma.h"

#include "stm32.h"

#include "integration/rtos.h"

typedef struct uart_def_s uart_def_t;
typedef struct uart_if_s uart_if_t;

struct uart_def_s {
    USART_TypeDef *reg;
    uint16_t id;
    int16_t IRQn;
};

#define UART_DEF(_UART, _ID)                           \
    (void *) &(const uart_def_t)                       \
    {                                                  \
        .reg = _UART, .id = _ID, .IRQn = _UART##_IRQn, \
    }

/*
 * Defined here, not in uart.c: the generated uart_md.c takes its size
 *
 * One task at a time writes and waits for the end of transmission (tx_write, tx_wait_done), and one task at a time
 * reads; the callers serialize, as the NFCP TX mutex does. tx_task is the writer while it may wait for the interrupt
 * handler, NULL otherwise
 */
struct uart_if_s {
    if_serial_t header;
    uart_def_t def; /* Keep a copy for quick access. Just a few bytes */
    if_serial_cf_t config;

    /* TX common; volatile: the writer sets tx_task before it checks the state that the interrupt handler changes */
    rtos_task_t *volatile tx_task;
    uint8_t *tx_buf;
    uint16_t tx_buf_size;

    /* TX mode, selected with header.tx_write and header.tx_wait_done; TXEIE is on in IRQ mode only */
    union {
        /* DMA mode: tx_buf holds one transfer */
        const dma_stream_def_t *dma;
        /* IRQ mode: tx_buf is a ring; one slot stays free, so head == tail means empty only */
        struct {
            volatile uint16_t head;
            volatile uint16_t tail;
        } ring;
    } tx;

    /* RX common */
    rtos_task_t *rx_task;
    uint8_t *rx_buf;
    uint16_t rx_buf_size;

    /* RX DMA mode (not implemented) */
    const dma_stream_def_t *rx_dma;

    /* RX IRQ mode; one slot stays free, so head == tail means empty only */
    volatile uint16_t rx_buf_head;
    volatile uint16_t rx_buf_tail; /* Volatile: the interrupt handler reads it for the free space */
    /* Bytes dropped on a full ring, and overruns of the receiver, each of one byte or more */
    fault_monitor_t *rx_lost;
};
