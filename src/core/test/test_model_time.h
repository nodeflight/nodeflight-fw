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
 * Support of the unit tests that let the model time go on without a simulation.
 */

#pragma once

#include "core/model_time.h"
#include "integration/rtos.h"

#include <stdint.h>

/**
 * Waits until at least ms milliseconds of model time have passed
 *
 * rtos_delay() alone can end up to a tick early, and on a loaded host the RTOS loses ticks.
 */
static inline void test_model_time_wait(
    uint32_t ms)
{
    model_time_t start = model_time_now();

    while (model_time_elapsed_us(model_time_now(), start) < ms * UINT64_C(1000)) {
        rtos_delay(1);
    }
}
