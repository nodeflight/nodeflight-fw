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
 * The batch mode of a simulation: runs the loaded configuration from time 0 to a given time, with the inputs from
 * records and the recorded values to records (docs/record_format.md), and ends the process. Exit status 0 stands for a
 * complete simulation. See docs/simulation.md.
 */

#pragma once

#include <stddef.h>

/**
 * Starts the batch mode if NODEFLIGHT_SIM_DURATION_US is set
 *
 * Called before the scheduler starts. Ends the process at a missing or invalid setting.
 */
void sim_batch_init(void);

/**
 * Writes `[<code>]: <text>` to the standard error and ends the process with a status other than 0
 */
__attribute__((
    noreturn,
    format(
        printf,
        2,
        3))) void
sim_batch_fail(
    const char *code,
    const char *fmt,
    ...);

/**
 * Allocates zeroed memory, or ends the process: a simulation has no USB to keep alive
 *
 * From the heap of the firmware, as malloc() takes a lock that a tick can leave held by a suspended task. Also after the
 * load, when rtos_alloc() refuses: the files of a batch are opened when the channels of the configuration are known.
 */
void *sim_batch_malloc(size_t size);
