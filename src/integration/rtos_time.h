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
 * Microseconds of the RTOS time, for execution times, load and short waits for hardware. Apart from rtos.h, as
 * FreeRTOSConfig.h takes its run time counter from here and is itself included by FreeRTOS.h; other code includes
 * integration/rtos.h.
 *
 * Not for anything that a simulation can speed up: see core/model_time.h.
 */

#pragma once

#include <stdint.h>

/**
 * Returns the time since the start in microseconds, also in a simulation that of the wall
 *
 * Wraps around after 2^32 us (about 71 minutes). Callable from tasks and from interrupts.
 */
uint32_t rtos_time_us(void);

/**
 * Waits for at least a number of microseconds, up to one more, without giving way to other tasks
 *
 * For delays that hardware requires and that are shorter than a tick. Longer ones use rtos_delay().
 */
void rtos_busy_wait_us(uint32_t us);
