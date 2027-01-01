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

/*
 * What the test of the gates needs of the board. Each board has a directory with its gate_test_board.h, for what is
 * constant or has to be fast, and gate_test_board.c
 */

#pragma once

#include "gate_test_board.h"

#include <stdbool.h>
#include <stdint.h>

/*
 * gate_test_board.h defines:
 *
 *   GATE_TEST_BOARD_TIMER_START         address of the register that starts the timer, a number for the assembly
 *   GATE_TEST_BOARD_TIMER_START_VALUE   what to write there
 *   GATE_TEST_BOARD_TIMER_CYCLES        cycles of the core for each tick of the timer
 *   GATE_TEST_BOARD_TIMER_IRQN          its interrupt
 *   GATE_TEST_BOARD_IRQS                number of the interrupts of the chip
 *   gate_test_board_timer_get()         returns the lower 16 bits of the running timer, also without privilege
 */

/** Opens the log */
void gate_test_board_init(void);
/** Starts the watchdog with 4 s, if it does not run already */
void gate_test_board_start_watchdog(void);
/** Also before the start */
void gate_test_board_feed_watchdog(void);
void gate_test_board_log_write(char c);
/** Waits until all is sent: a restart cuts off the rest */
void gate_test_board_log_flush(void);

/** Keeps a value of 16 bits over a software reset */
void gate_test_board_set_kept(uint16_t value);
/** Returns the value, or another one after a reset that does not keep it */
uint16_t gate_test_board_get_kept(void);

/**
 * Takes the write access to all RAM but the block of the stage from the code without privilege, and gives it the timer. It
 * can read the RAM and the flash
 */
void gate_test_board_set_regions(
    void *stage,
    uint32_t size);

void gate_test_board_timer_init(void);
/** Stops the timer, and sets its interrupt to a number of ticks after the next start */
void gate_test_board_timer_set(uint32_t ticks);
/** Starts the timer without the interrupt, for gate_test_board_timer_get() */
void gate_test_board_timer_run(void);
/** In the interrupt: stops the timer, and returns the ticks since the event */
uint32_t gate_test_board_timer_take(void);

/** Stops the tick of the kernel and the interrupt of the system time */
void gate_test_board_stop_interrupts(void);
