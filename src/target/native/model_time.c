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

#include "core/model_time.h"
#include "model_time_sim.h"
#include "systime.h"

#include "integration/rtos.h"

typedef enum {
    MODEL_TIME_HOST,
    MODEL_TIME_SIMULATED,
} model_time_source_t;

/* The member in use follows from source */
static struct {
    volatile model_time_source_t source;
    union {
        /* MODEL_TIME_SIMULATED */
        volatile uint64_t simulated_us;
    } u;
} model_time;

model_time_t model_time_now(
    void)
{
    return (model_time_t) {
        .us = (model_time.source == MODEL_TIME_SIMULATED) ? model_time.u.simulated_us : systime_get_us(),
    };
}

void model_time_simulate(
    void)
{
    rtos_critical_enter();
    model_time.u.simulated_us = 0;
    model_time.source = MODEL_TIME_SIMULATED;
    rtos_critical_exit();
}

void model_time_set(
    model_time_t time)
{
    /* One store on a 64-bit host */
    model_time.u.simulated_us = time.us;
}
