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

/* A call of a driver that is measured */
typedef struct call_time_s {
    uint32_t start_us;
    /* Of the calling task, outside of the call */
    unsigned int priority;
} call_time_t;

/**
 * Starts the measurement of a call, in which no schedule runs
 *
 * The limit for a function of a driver leaves out the tasks of a higher priority, and a schedule of another test would
 * count. The calling task has the highest priority until call_time_end(). Interrupts still count.
 */
call_time_t call_time_start(void);

/**
 * Returns the time since call_time_start() in microseconds, and gives the calling task its priority back
 */
int32_t call_time_end(const call_time_t *call);
