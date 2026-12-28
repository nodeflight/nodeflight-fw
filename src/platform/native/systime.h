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

/**
 * System time of the native target
 *
 * The time of the host's monotonic clock, from the start of the program, or
 * the simulated time once systime_simulate() is called.
 */

/**
 * Start the time of the host's clock
 *
 * The time is counted from this call.
 */
void systime_init(void);

/**
 * Get the system time in microseconds
 *
 * Wraps around after about 71 minutes.
 */
uint32_t systime_get_runtime(void);

/**
 * Get the time of the host's clock since systime_init in microseconds, also
 * while the system time is simulated
 *
 * The run time counter of FreeRTOS: the load of the tasks is in time of the
 * host, as a run takes no simulated time.
 */
uint32_t systime_get_host(void);

/**
 * Get the system time in ticks of FreeRTOS: its tick count, or the simulated
 * time rounded down once systime_simulate() is called
 */
uint64_t systime_get_tick_count(void);

/**
 * Make the system time simulated, from 0 on
 *
 * It stands still between calls of systime_set_simulated().
 */
void systime_simulate(void);

/**
 * Get the simulated time in microseconds; valid after systime_simulate()
 */
uint64_t systime_get_simulated(void);

/**
 * Set the simulated time in microseconds; valid after systime_simulate()
 */
void systime_set_simulated(uint64_t time_us);
