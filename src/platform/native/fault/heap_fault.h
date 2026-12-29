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

/**
 * Counts an allocation, and returns whether it is to fail
 *
 * Fails the allocation with the number in the environment variable NODEFLIGHT_FAULT_ALLOC, the first one is 1, and
 * all after it, as with a heap that is used up. Without the variable none fails. Only in the target `fault`, a test
 * build of the simulator.
 */
bool heap_fault_next(void);
