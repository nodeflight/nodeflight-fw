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
 * Integration for freertos heap.
 *
 * Quite similar to heap_1, but uses symbols from linker to allocate memory for the buffer.
 *
 * heap_alloc() serves rtos_alloc() (integration/rtos.h). FreeRTOS is built without dynamic allocation. Nothing is ever
 * freed.
 */

#include "FreeRTOS.h"
#include "task.h"

#include "integration/heap.h"

#ifdef HEAP_FAULT
#include "platform/native/fault/heap_fault.h"
#endif

#define ALIGN_BYTES 4

#if ALIGN_BYTES & (ALIGN_BYTES - 1)
#error ALIGN_BYTES must be a power of 2
#endif

/* Heap defined by linker script */
extern uint8_t __heap_start[];
extern uint8_t __heap_end[];

static uint8_t *cur_alloc;

void *heap_alloc(
    size_t size)
{
    uint8_t *block = NULL;
    size_t req_size;

    /* Always allocate aligned */
    req_size = (size + portBYTE_ALIGNMENT_MASK) & ~portBYTE_ALIGNMENT_MASK;

    vTaskSuspendAll();

#ifdef HEAP_FAULT
    if (heap_fault_next()) {
        xTaskResumeAll();
        return NULL;
    }
#endif

    /* Compares sizes: the address behind a large block can wrap */
    if (req_size <= (size_t) (__heap_end - cur_alloc)) {
        /* Successful allocation */
        block = cur_alloc;
        cur_alloc += req_size;
    }

    xTaskResumeAll();

    return (void *) block;
}

void heap_init(
    void)
{
    cur_alloc = __heap_start;
}

uint32_t heap_get_size(
    void)
{
    return __heap_end - __heap_start;
}

uint32_t heap_get_usage(
    void)
{
    return cur_alloc - __heap_start;
}
