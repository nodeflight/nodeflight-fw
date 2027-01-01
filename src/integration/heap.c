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

/*
 * The memory between the symbols of the linker script, handed out from both ends and never freed:
 *
 *   __heap_start                                          __heap_end
 *   | memory of the stages ->      free      <- kernel memory |
 *
 * So the memory of a stage is one block, without an object of the kernel in it.
 *
 * The pool of heap_alloc_fast() is not a part of it, but static data of the target.
 *
 * heap_alloc(), heap_alloc_fast() and heap_alloc_stage() serve rtos_alloc(), rtos_alloc_fast() and rtos_alloc_stage()
 * (integration/rtos.h). FreeRTOS is built without dynamic allocation.
 */

#include "FreeRTOS.h"
#include "task.h"

#include "integration/heap.h"

#include <stdbool.h>

#ifdef HEAP_FAULT
#include "target/native/fault/heap_fault.h"
#endif

/* Defined by the linker script, both aligned to portBYTE_ALIGNMENT */
extern uint8_t __heap_start[];
extern uint8_t __heap_end[];

/* The free memory: from the end of the memory of the stages to the start of the kernel memory */
static uint8_t *heap_free_start;
static uint8_t *heap_free_end;

/* The free memory of the pool. Both NULL without one */
static uint8_t *heap_fast_start;
static uint8_t *heap_fast_end;

static size_t heap_get_free(
    void)
{
    return (size_t) (heap_free_end - heap_free_start);
}

/**
 * Rounds a size up to the size of its block; returns false when that does not fit in the free bytes, a multiple of the
 * alignment. Runs with the scheduler suspended
 */
static bool heap_fits(
    size_t *size,
    size_t free)
{
#ifdef HEAP_FAULT
    if (heap_fault_next()) {
        return false;
    }
#endif
    /*
     * Before the rounding, which wraps for a size near the limit of size_t. A size that fits still does after it, as the
     * free bytes are a multiple of the alignment
     */
    if (*size > free) {
        return false;
    }
    *size = (*size + portBYTE_ALIGNMENT_MASK) & ~(size_t) portBYTE_ALIGNMENT_MASK;
    return true;
}

void *heap_alloc(
    size_t size)
{
    uint8_t *block = NULL;

    vTaskSuspendAll();
    if (heap_fits(&size, heap_get_free())) {
        heap_free_end -= size;
        block = heap_free_end;
    }
    xTaskResumeAll();

    return block;
}

void *heap_alloc_fast(
    size_t size)
{
    uint8_t *block = NULL;

    /* Before heap_fits(), which ends a test of a failed allocation already here */
    if (heap_fast_start == heap_fast_end) {
        return heap_alloc(size);
    }

    vTaskSuspendAll();
    if (heap_fits(&size, (size_t) (heap_fast_end - heap_fast_start))) {
        block = heap_fast_start;
        heap_fast_start += size;
    }
    xTaskResumeAll();

    return block != NULL ? block : heap_alloc(size);
}

void *heap_alloc_stage(
    size_t size)
{
    uint8_t *block = NULL;

    vTaskSuspendAll();
    if (heap_fits(&size, heap_get_free())) {
        block = heap_free_start;
        heap_free_start += size;
    }
    xTaskResumeAll();

    return block;
}

void heap_init(
    void)
{
    heap_free_start = __heap_start;
    heap_free_end = __heap_end;
    heap_fast_start = NULL;
    heap_fast_end = NULL;
}

void heap_set_fast(
    uint8_t *memory,
    size_t size)
{
    configASSERT((uintptr_t) memory % portBYTE_ALIGNMENT == 0 && size % portBYTE_ALIGNMENT == 0);
    heap_fast_start = memory;
    heap_fast_end = memory + size;
}

const uint8_t *heap_get_stage_end(
    void)
{
    return heap_free_start;
}

uint32_t heap_get_size(
    void)
{
    return __heap_end - __heap_start;
}

uint32_t heap_get_usage(
    void)
{
    return heap_get_size() - (uint32_t) heap_get_free();
}
