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

#include "core/interface_types.h"
#include "platform/nrf52/peripheral/uart_md.h"

#include "integration/rtos.h"

#include "nrf.h"

typedef struct uart_def_s uart_def_t;
typedef struct uart_if_s uart_if_t;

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
 * the NFCP TX mutex does
 */
struct uart_if_s {
    if_serial_t header;

    /*
     * The task that waits for the end of the transmission, NULL otherwise. Volatile, as tx_busy: the task sets it
     * before it checks tx_busy, which the interrupt handler clears before it reads tx_task
     */
    rtos_task_t *volatile tx_task;
    /* From the start of a transmission until the transmitter has stopped; the EasyDMA reads tx_buf meanwhile */
    volatile bool tx_busy;
    /* The width of TXD.MAXCNT (nRF52840 PS v1.7, 6.34.9.32, page 531) */
    uint16_t tx_buf_size;
    uint8_t *tx_buf;
};
