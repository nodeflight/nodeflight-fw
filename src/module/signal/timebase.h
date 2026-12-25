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

#include <stdint.h>

/**
 * Returns the time from last_us to now_us in seconds, two readings of systime_get_runtime()
 *
 * The unsigned difference stays correct across the wrap of the 32-bit counter. Below 2^24 us (16.7 s) the result is
 * exact to the microsecond; above, the float rounds it.
 */
static inline float timebase_elapsed_sec(
    uint32_t now_us,
    uint32_t last_us)
{
    return (float) (uint32_t) (now_us - last_us) * 1.0e-6f;
}
