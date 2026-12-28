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

#include "systime.h"

#include "FreeRTOS.h"
#include "task.h"

#include <time.h>

typedef enum {
    SYSTIME_HOST,
    SYSTIME_SIMULATED,
} systime_source_t;

static struct timespec systime_start;

/* The source of systime_get_runtime(); the member in use follows from source */
static struct {
    volatile systime_source_t source;
    union {
        /* SYSTIME_SIMULATED */
        volatile uint64_t simulated_us;
    } u;
} systime_time;

void systime_init(
    void)
{
    clock_gettime(CLOCK_MONOTONIC, &systime_start);
}

uint64_t systime_get_us(
    void)
{
    struct timespec now;
    int64_t us;

    clock_gettime(CLOCK_MONOTONIC, &now);
    us = (int64_t) (now.tv_sec - systime_start.tv_sec) * 1000000 + (now.tv_nsec - systime_start.tv_nsec) / 1000;

    return (uint64_t) us;
}

uint32_t systime_get_runtime(
    void)
{
    return (systime_time.source == SYSTIME_SIMULATED) ? (uint32_t) systime_time.u.simulated_us
                                                      : (uint32_t) systime_get_us();
}

uint64_t systime_get_tick_count(
    void)
{
    return (systime_time.source == SYSTIME_SIMULATED) ? systime_time.u.simulated_us / (1000000 / configTICK_RATE_HZ)
                                                      : xTaskGetTickCount();
}

void systime_simulate(
    void)
{
    taskENTER_CRITICAL();
    systime_time.u.simulated_us = 0;
    systime_time.source = SYSTIME_SIMULATED;
    taskEXIT_CRITICAL();
}

uint64_t systime_get_simulated(
    void)
{
    return systime_time.u.simulated_us;
}

void systime_set_simulated(
    uint64_t time_us)
{
    /* One store on a 64-bit host */
    systime_time.u.simulated_us = time_us;
}
