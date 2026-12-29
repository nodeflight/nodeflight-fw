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

/* A counter behind a clock divider: the divider, and the counts per period */
typedef struct clkdiv_s {
    uint32_t divider;
    uint32_t period_ticks;
} clkdiv_t;

/* What the hardware has and the caller accepts, limits included. No minimum is 0 */
typedef struct clkdiv_range_s {
    uint32_t divider_min;
    uint32_t divider_max;
    uint32_t period_ticks_min;
    uint32_t period_ticks_max;
} clkdiv_range_t;

/**
 * Finds the divider and the period whose product is closest to clock_hz / frequency_hz, rounded to an integer
 *
 * Of several that are equally close, it takes the smallest divider, so the finest ticks. A search without an exact
 * product tries each divider that fits: for the start, not for an interrupt.
 *
 * @param clock_hz clock before the divider
 * @param frequency_hz wanted periods per second
 * @return false if nothing in the range fits
 */
bool clkdiv_find(
    uint32_t clock_hz,
    uint32_t frequency_hz,
    const clkdiv_range_t *range,
    clkdiv_t *found);

/**
 * Returns whether the divider and the period are within the range
 */
bool clkdiv_is_in_range(
    const clkdiv_t *clkdiv,
    const clkdiv_range_t *range);

/**
 * Returns the periods per second in 1/100 Hz, rounded
 */
uint64_t clkdiv_rate_centihz(
    uint32_t clock_hz,
    const clkdiv_t *clkdiv);

/**
 * Returns the length of a period in seconds
 */
float clkdiv_period_sec(
    uint32_t clock_hz,
    const clkdiv_t *clkdiv);
