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

#include "integration/rtos.h"

/**
 * Allocates zeroed memory for a test, as the loader does for a module, and ends the test program when it does not fit
 */
static inline void *test_alloc(
    size_t size)
{
    void *block = NULL;

    RTOS_ASSERT(rtos_alloc_stage(&block, size) == 0);
    return block;
}
