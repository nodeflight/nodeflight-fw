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

#include <stddef.h>
#include <stdint.h>

/**
 * Empties the heap; runs before any allocation
 */
void heap_init(void);

/**
 * Allocates memory from the bump heap, aligned to portBYTE_ALIGNMENT
 *
 * Returns NULL when the heap is exhausted. Memory is neither cleared nor ever
 * freed.
 */
void *heap_alloc(size_t size);

uint32_t heap_get_size(void);

uint32_t heap_get_usage(void);
