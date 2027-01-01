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

#include <stdbool.h>
#include <stdint.h>

/* A change of a line, in the order of their times */
typedef struct pulse_check_edge_s {
    /* Of any start; wraps around after 2^32 ns */
    uint32_t time_ns;
    /* After the edge, true for the level of a pulse */
    bool active;
} pulse_check_edge_t;

typedef struct pulse_check_widths_s {
    uint32_t first_ns;
    uint32_t second_ns;
    uint32_t tolerance_ns;
} pulse_check_widths_t;

typedef struct pulse_check_result_s {
    int32_t pulses;
    /* Pulses with the first and the second width */
    int32_t first;
    int32_t second;
    /* Pulses with another width, and edges to the level that the line has already: one between them was lost */
    int32_t other;
    /* Of the first 32 pulses, from bit 0 on: 1 for the second width */
    uint32_t bits;
    /* From the start of a pulse to the next, 0 with less than two pulses */
    uint32_t period_min_ns;
    uint32_t period_max_ns;
    uint32_t period_mean_ns;
    /* Largest difference of a pulse from the closer one of the two widths */
    uint32_t width_error_ns;
} pulse_check_result_t;

/**
 * Compares pulses with two widths. A pulse that had started before the first edge does not count, nor one without an end
 */
void pulse_check_compare(
    const pulse_check_edge_t *edges,
    int32_t count,
    const pulse_check_widths_t *widths,
    pulse_check_result_t *result);
