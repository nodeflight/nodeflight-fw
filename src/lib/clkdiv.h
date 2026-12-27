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

/* Largest divider of a prescaler with 16 bits that counts from 0 */
#define CLKDIV_MAX UINT32_C(65536)

/**
 * Finds the divider from 1 to CLKDIV_MAX closest to clock_hz / wanted_hz
 *
 * A rate above the clock gets the divider 1, the highest rate there is.
 *
 * @return false if the rate is too low for the largest divider
 */
bool clkdiv_nearest(
    uint32_t clock_hz,
    uint32_t wanted_hz,
    uint32_t *divider);

/**
 * Returns the rate of a counter with period_ticks behind the divider, in 1/100 Hz, rounded
 */
uint64_t clkdiv_rate_centihz(
    uint32_t clock_hz,
    uint32_t divider,
    uint32_t period_ticks);
