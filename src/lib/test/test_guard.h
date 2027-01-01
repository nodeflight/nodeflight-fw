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
#include <string.h>

/* At least the alignment of each type, so that no gap separates the value from the bytes before it */
#define TEST_GUARD_SIZE 16
#define TEST_GUARD_BYTE 0xa5

/**
 * Declares a value between guard bytes, such as TEST_GUARDED(uint8_t[32]) digest
 */
#define TEST_GUARDED(type)                                         \
    struct {                                                       \
        _Alignas(TEST_GUARD_SIZE) uint8_t before[TEST_GUARD_SIZE]; \
        __typeof__(type) value;                                    \
        uint8_t after[TEST_GUARD_SIZE];                            \
    }

/**
 * Sets the guard bytes, and the value to the same byte
 */
#define TEST_GUARD_SET(guarded) memset(&(guarded), TEST_GUARD_BYTE, sizeof(guarded))

/**
 * Returns whether a number of bytes still have the value of a guard
 */
static inline bool test_guard_is_kept(
    const void *bytes,
    size_t size)
{
    const uint8_t *byte = bytes;
    size_t i;

    for (i = 0; i < size; i++) {
        if (byte[i] != TEST_GUARD_BYTE) {
            return false;
        }
    }
    return true;
}

/**
 * Fails the test if a write went beyond the value
 */
#define ASSERT_GUARD(guarded)                                             \
    ASSERT(                                                               \
        test_guard_is_kept((guarded).before, sizeof((guarded).before)) && \
        test_guard_is_kept((guarded).after, sizeof((guarded).after)))
