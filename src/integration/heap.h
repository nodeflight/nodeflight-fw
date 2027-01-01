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
 * Empties the heap, and removes the pool; runs before any allocation
 */
void heap_init(void);

/**
 * Gives the pool of heap_alloc_fast() its memory: for platform_init() of a target whose heap is slower than another part
 * of its RAM
 *
 * @param memory aligned as the heap, as is the size, and not reached by any stage
 */
void heap_set_fast(
    uint8_t *memory,
    size_t size);

/**
 * Allocates kernel memory, from the end of the heap downwards, aligned to portBYTE_ALIGNMENT
 *
 * Returns NULL when the block does not fit. Memory is neither cleared nor ever freed.
 */
void *heap_alloc(size_t size);

/**
 * As heap_alloc(), from the pool while the block fits there. A target without a pool has only the heap
 *
 * For small objects of the kernel that the calls of a stage use. No stage writes to the pool, and no DMA uses it.
 */
void *heap_alloc_fast(size_t size);

/**
 * As heap_alloc(), for the memory of a stage, from the start of the heap upwards
 */
void *heap_alloc_stage(size_t size);

/**
 * Returns the end of the memory that heap_alloc_stage() has handed out: the address of its next block
 */
const uint8_t *heap_get_stage_end(void);

uint32_t heap_get_size(void);

/**
 * Returns the bytes in use at both ends, without the pool of heap_alloc_fast()
 */
uint32_t heap_get_usage(void);
