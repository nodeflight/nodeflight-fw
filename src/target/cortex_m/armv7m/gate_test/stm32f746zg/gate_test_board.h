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

/* The NUCLEO-F746ZG, see gate_test_port.h */

#pragma once

#include "stm32.h"

#include <stdint.h>

/* TIM9, CR1: URS and CEN. Its clock is that of the core */
#define GATE_TEST_BOARD_TIMER_START       0x40014000
#define GATE_TEST_BOARD_TIMER_START_VALUE 5
#define GATE_TEST_BOARD_TIMER_CYCLES      1
#define GATE_TEST_BOARD_TIMER_IRQN        TIM1_BRK_TIM9_IRQn

/* RM0385 rev 9, 10.1.2, table 46 */
#define GATE_TEST_BOARD_IRQS (SPDIF_RX_IRQn + 1)

static inline uint32_t gate_test_board_timer_get(
    void)
{
    return TIM9->CNT;
}
