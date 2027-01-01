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

#include "core/interface_types.h"
#include "target/driver_test/pulse_check.h"

#include <stdbool.h>
#include <stdint.h>

/*
 * The edges of a fast burst at one input. The hardware stores the time of each edge, and a loop takes it before the
 * next one: the loop has no influence on the times, and the hardware reports an edge that came too early for it.
 */

typedef struct edge_capture_result_s {
    int32_t count;
    /* The record is not complete. The measurement failed, which says nothing about the pulses */
    bool lost;
} edge_capture_result_t;

/**
 * Starts with the next edge of an input, which is set up with GPIO_MODE_IN. Called with interrupts off, until the end
 * of edge_capture_take()
 *
 * @return 0, or -1 for an input whose timer does not store the time of an edge
 */
int edge_capture_start(if_gpio_handle_t input);

/**
 * Takes the edges until a time is over, 200 us at most. The line has to be idle at the start: the first edge starts a
 * pulse
 */
edge_capture_result_t edge_capture_take(
    pulse_check_edge_t *edges,
    int32_t count_max,
    uint32_t time_us);
