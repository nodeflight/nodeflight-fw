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

#include "core/platform.h"
#include "core/random.h"
#include "integration/rtos.h"

static rtos_core_mutex_t random_mutex;

void random_init(
    void)
{
    rtos_core_mutex_init(&random_mutex);
}

uint32_t random_get(
    void)
{
    uint32_t random = 0;
    if (!rtos_core_mutex_take(&random_mutex, RTOS_WAIT_FOREVER)) {
        /* Should never happen */
        return 0;
    }
    random = platform_random_get();
    rtos_core_mutex_give(&random_mutex);
    return random;
}
