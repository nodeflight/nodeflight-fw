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

/* For the targets whose timers have no bursts */

#include "target/driver_test/edge_capture.h"

int edge_capture_start(
    if_gpio_handle_t input)
{
    (void) input;
    return -1;
}

edge_capture_result_t edge_capture_take(
    pulse_check_edge_t *edges,
    int32_t count_max,
    uint32_t time_us)
{
    (void) edges;
    (void) count_max;
    (void) time_us;
    return (edge_capture_result_t) {.count = 0, .lost = true};
}
