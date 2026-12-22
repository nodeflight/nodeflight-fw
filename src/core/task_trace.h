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

/**
 * Print out task information
 */

/**
 * Setup task trace
 */
void task_trace_init(
    void);

/**
 * Print one task trace
 *
 * Note that it will save infomration about runtime between prints for
 * calculating moving averages
 */
void task_trace_print(
    void);

/**
 * Prints a task trace every 10 seconds, starting after 1 second
 *
 * Never returns while the trace facility of FreeRTOS is enabled; returns at
 * once otherwise.
 */
void task_trace_run(
    void);
