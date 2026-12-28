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

/**
 * Extends a hardware counter by the number of its overflows, which its interrupt counts
 *
 * The interrupt can wait, for a reader with masked interrupts or of the same priority. An overflow that is pending
 * while low is in the lower half came before the read of low, so it counts; in the upper half it came after. Right as
 * long as the interrupt waits for less than half a period.
 *
 * The caller reads overflows, low and pending in this order, and again if overflows has changed since.
 *
 * @param overflows overflows that the interrupt has counted
 * @param low       value of the counter, below 2^bits
 * @param pending   flag of an overflow that the interrupt has not counted
 * @param bits      width of the counter, 1 to 32
 */
static inline uint64_t counter_extend(
    uint32_t overflows,
    uint32_t low,
    bool pending,
    unsigned int bits)
{
    if (pending && (low >> (bits - 1)) == 0) {
        overflows++;
    }
    return (uint64_t) overflows << bits | low;
}
