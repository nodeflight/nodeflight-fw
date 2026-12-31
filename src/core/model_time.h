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

/*
 * The time that the model runs in: the schedules, and all that modules calculate from time. A simulation sets it, and
 * it stands still during a run; on a board, the 1 us counter of the chip gives it. The model trusts it, permits to arm
 * included.
 *
 * It is not the time of the RTOS (integration/rtos.h), in which tasks wait, hardware reacts and execution times are
 * measured. No value of one is a value of the other.
 */

/**
 * A model time, in microseconds from the start; wraps to 0 after 8.9 years on the STM32, and after 584000 years on the
 * other chips
 *
 * A struct, so that it does not convert to or from a number of ticks.
 */
typedef struct model_time_s {
    uint64_t us;
} model_time_t;

/**
 * Returns the model time, from tasks and from interrupts
 */
model_time_t model_time_now(void);

/**
 * Returns the microseconds from last to now
 */
static inline uint64_t model_time_elapsed_us(
    model_time_t now,
    model_time_t last)
{
    return now.us - last.us;
}

/**
 * Returns the time from last to now in seconds, below 2^32 us, about 71 minutes
 *
 * Below 2^24 us (16.7 s) the result is exact to the microsecond; above, the float rounds it.
 */
static inline float model_time_elapsed_sec(
    model_time_t now,
    model_time_t last)
{
    return (float) (uint32_t) model_time_elapsed_us(now, last) * 1.0e-6f;
}

/**
 * Returns the whole milliseconds; wraps with the model time
 */
static inline uint64_t model_time_get_ms(
    model_time_t time)
{
    /* us / 8 / 125, by hand in digits of 16 bits: the chips divide 32 bits, and 64 bits are a call of the library. A
     * remainder below 125 and a digit fit in 32 bits, and give a digit of the quotient. */
    uint64_t rest = time.us >> 3;
    uint32_t digit = (uint32_t) (rest >> 48);
    uint32_t high = digit / 125;
    uint32_t low;

    digit = (digit % 125) << 16 | ((uint32_t) (rest >> 32) & 0xffff);
    high = high << 16 | digit / 125;
    digit = (digit % 125) << 16 | ((uint32_t) rest >> 16);
    low = digit / 125;
    digit = (digit % 125) << 16 | ((uint32_t) rest & 0xffff);
    low = low << 16 | digit / 125;
    return (uint64_t) high << 32 | low;
}
