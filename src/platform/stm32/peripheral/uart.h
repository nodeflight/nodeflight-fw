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

#include "core/interface_types.h"
#include "platform/stm32/peripheral/uart_md.h"
#include "platform/stm32/resource/dma.h"

#include "stm32.h"

#include "FreeRTOS.h"
#include "task.h"

typedef struct uart_def_s uart_def_t;
typedef struct uart_if_s uart_if_t;

struct uart_def_s {
    USART_TypeDef *reg;
    uint16_t id;
    int16_t IRQn;
};

#define UART_DEF(_UART, _ID) \
    (void *) &(const uart_def_t) { \
        .reg = _UART, \
        .id = _ID, \
        .IRQn = _UART ## _IRQn \
    }

/* Defined here, not in uart.c: the generated uart_md.c takes its size */
struct uart_if_s {
    if_serial_t header;
    uart_def_t def; /* Keep a copy for quick access. Just a few bytes */
    if_serial_cf_t config;

    /* TX common */
    TaskHandle_t tx_task;
    uint8_t *tx_buf;
    uint16_t tx_buf_size;

    /* TX DMA mode (tx_dma == NULL means irq mode) */
    const dma_stream_def_t *tx_dma;

    /* TX IRQ mode */
    volatile uint16_t tx_buf_head;
    volatile uint16_t tx_buf_tail;

    /* RX common */
    TaskHandle_t rx_task;
    uint8_t *rx_buf;
    uint16_t rx_buf_size;

    /* RX DMA mode (not implemented) */
    const dma_stream_def_t *rx_dma;

    /* RX IRQ mode */
    volatile uint16_t rx_buf_head;
    uint16_t rx_buf_tail;
};
