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

#include "integration/rtos_time.h"

#include "integration/fast_code.h"

#include "systime.h"

FAST_CODE uint32_t rtos_time_us(
    void)
{
    return (uint32_t) systime_get_us();
}

void rtos_busy_wait_us(
    uint32_t us)
{
    uint32_t start = rtos_time_us();

    /* The first step of the counter can follow at once, so us steps take less than us */
    while (rtos_time_us() - start <= us) {
    }
}
