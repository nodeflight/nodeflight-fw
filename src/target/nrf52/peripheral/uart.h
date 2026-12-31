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

#include <stdbool.h>
#include <stdint.h>

#include "core/fault_monitor.h"
#include "core/interface_types.h"
#include "lib/serial_rx.h"
#include "target/nrf52/peripheral/uart_md.h"

#include "integration/rtos.h"

#include "nrf.h"

typedef struct uart_def_s uart_def_t;
typedef struct uart_if_s uart_if_t;

/* The register block that is in use. The UART and the UARTE of a unit share their registers */
typedef enum uart_mode_e {
    UART_MODE_OFF = 0,
    /* UARTE: transmission by EasyDMA, no reception */
    UART_MODE_DMA,
    /* UART: both directions by an interrupt per byte */
    UART_MODE_IRQ
} uart_mode_t;

struct uart_def_s {
    NRF_UARTE_Type *reg;
    uint8_t id;
    IRQn_Type irqn;
};

#define UART_DEF(_REG, _ID, _IRQN)             \
    (void *) &(const uart_def_t)               \
    {                                          \
        .reg = _REG, .id = _ID, .irqn = _IRQN, \
    }

/*
 * Defined here, not in uart.c: the generated uart_md.c takes its size
 *
 * One task at a time writes and waits for the end of transmission (tx_write, tx_wait_done); the callers serialize, as
 * the NFCP TX mutex does. One task at a time reads.
 */
struct uart_if_s {
    if_serial_t header;
    uart_mode_t mode;
    /* Bytes dropped on a full ring, and overruns of the receiver, each of one byte or more */
    fault_monitor_t *rx_lost;

    /*
     * The task that waits for the end of the transmission, NULL otherwise. Volatile, as tx_busy: the task sets it
     * before it checks tx_busy, which the interrupt handler clears before it reads tx_task
     */
    rtos_task_t *volatile tx_task;
    /* From the start of a transmission until the last byte is on the wire; the hardware or the handler reads tx_buf */
    volatile bool tx_busy;
    /* The width of TXD.MAXCNT (nRF52840 PS v1.7, 6.34.9.32, page 531) */
    uint16_t tx_buf_size;
    uint8_t *tx_buf;

    /* The buffer stays from the first configure on; the rest is in use with UART_MODE_IRQ only */
    struct {
        /* The bytes of tx_buf to send, and those that are in TXD or out */
        uint16_t tx_count;
        uint16_t tx_pos;
        /* The task of the last rx_read; set before it checks the ring */
        rtos_task_t *volatile rx_task;
        serial_rx_t rx;
        /* Bytes with an error of the frame or a break (ERRORSRC), for the debugger; wraps */
        uint32_t rx_errors;
    } irq;
};
