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

/* For a chip without its own file: a read of the clock */

#include "target/driver_test/edge_time.h"

#include "integration/rtos_time.h"

void edge_time_start(
    if_gpio_handle_t input)
{
    (void) input;
}

uint32_t edge_time_us(
    void)
{
    return (uint32_t) rtos_time_us();
}
