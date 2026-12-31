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

#include <stdint.h>

#include "core/fault_monitor.h"
#include "core/interface_types.h"
#include "target/rp2350/peripheral/uart_md.h"

#include "RP2350.h"
#include "hardware/regs/resets.h"
#include "hardware/structs/uart.h"

#include "integration/rtos.h"

typedef struct uart_def_s uart_def_t;
typedef struct uart_if_s uart_if_t;

struct uart_def_s {
    uart_hw_t *reg;
    uint32_t reset_bits;
    int16_t IRQn;
    uint8_t id;
};

#define UART_DEF(_ID)                                                                                                \
    (void *) &(const uart_def_t)                                                                                     \
    {                                                                                                                \
        .reg = uart##_ID##_hw, .reset_bits = RESETS_RESET_UART##_ID##_BITS, .IRQn = UART##_ID##_IRQ_IRQn, .id = _ID, \
    }

/*
 * Defined here, not in uart.c: the generated uart_md.c takes its size
 *
 * One task at a time writes and waits for the end of transmission (tx_write, tx_wait_done), and one task at a time
 * reads; the callers serialize, as the NFCP TX mutex does. Only the interrupt handler accesses the FIFOs. In both
 * rings one slot stays free, so head == tail means empty only.
 */
struct uart_if_s {
    if_serial_t header;
    uart_def_t def; /* Keep a copy for quick access. Just a few bytes */
    if_serial_cf_t config;

    /*
     * The task that waits until at most tx_wake_level bytes are left in the ring, NULL otherwise. The task sets it
     * after the level, the interrupt handler clears it as it notifies
     */
    rtos_task_t *volatile tx_task;
    volatile uint16_t tx_wake_level;
    uint16_t tx_buf_size;
    uint8_t *tx_buf;
    volatile uint16_t tx_buf_head;
    volatile uint16_t tx_buf_tail;

    /* The task of the last rx_read; set before it checks the ring */
    rtos_task_t *volatile rx_task;
    uint8_t *rx_buf;
    uint16_t rx_buf_size;
    volatile uint16_t rx_buf_head;
    volatile uint16_t rx_buf_tail;
    /* Bytes dropped on a full ring, and overruns of the FIFO, each of one byte or more */
    fault_monitor_t *rx_lost;
};
