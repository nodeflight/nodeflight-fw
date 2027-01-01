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

/* The nRF52840-DK, see gate_test_port.h. All pages are of the nRF52840 Product Specification v1.7 */

#pragma once

#include "nrf.h"

#include <stdint.h>

/* TIMER3, TASKS_START. It counts with 16 MHz, the core with 64 MHz (6.30, page 463) */
#define GATE_TEST_BOARD_TIMER_START       0x4001a000
#define GATE_TEST_BOARD_TIMER_START_VALUE 1
#define GATE_TEST_BOARD_TIMER_CYCLES      4
#define GATE_TEST_BOARD_TIMER_IRQN        TIMER3_IRQn

#define GATE_TEST_BOARD_IRQS (SPIM3_IRQn + 1)

/* The capture register for the reads. The first one has the event of the interrupt */
#define GATE_TEST_BOARD_TIMER_CC 1

static inline uint32_t gate_test_board_timer_get(
    void)
{
    NRF_TIMER3->TASKS_CAPTURE[GATE_TEST_BOARD_TIMER_CC] = 1;
    return NRF_TIMER3->CC[GATE_TEST_BOARD_TIMER_CC];
}
