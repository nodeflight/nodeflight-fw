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

#include "integration/rtos.h"
#include "integration/rtos_time.h"
#include "target/driver_test/call_time.h"

call_time_t call_time_start(
    void)
{
    call_time_t call = {.priority = rtos_priority_raise()};

    call.start_us = rtos_time_us();
    return call;
}

int32_t call_time_end(
    const call_time_t *call)
{
    int32_t time = (int32_t) (rtos_time_us() - call->start_us);

    rtos_priority_restore(call->priority);
    return time;
}
