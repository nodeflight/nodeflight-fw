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
 * heap_alloc() and heap_alloc_stage() serve rtos_alloc() and rtos_alloc_stage() (integration/rtos.h). FreeRTOS is built
 * without dynamic allocation.
 */

#include "FreeRTOS.h"
#include "task.h"

#include "integration/heap.h"

#include <stdbool.h>

#ifdef HEAP_FAULT
#include "platform/native/fault/heap_fault.h"
#endif

/* Defined by the linker script, both aligned to portBYTE_ALIGNMENT */
extern uint8_t __heap_start[];
extern uint8_t __heap_end[];

/* The free memory: from the end of the memory of the stages to the start of the kernel memory */
static uint8_t *heap_free_start;
static uint8_t *heap_free_end;

/**
 * Rounds a size up to the size of its block; returns false when that does not fit. Runs with the scheduler suspended
 */
static bool heap_fits(
    size_t *size)
{
#ifdef HEAP_FAULT
    if (heap_fault_next()) {
        return false;
    }
#endif
    /*
     * Before the rounding, which wraps for a size near the limit of size_t. The free memory is a multiple of the
     * alignment, so a size that fits still does after it
     */
    if (*size > (size_t) (heap_free_end - heap_free_start)) {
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
    if (heap_fits(&size)) {
        heap_free_end -= size;
        block = heap_free_end;
    }
    xTaskResumeAll();

    return block;
}

void *heap_alloc_stage(
    size_t size)
{
    uint8_t *block = NULL;

    vTaskSuspendAll();
    if (heap_fits(&size)) {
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
    return heap_get_size() - (uint32_t) (heap_free_end - heap_free_start);
}
