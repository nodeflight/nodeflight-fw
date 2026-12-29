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
 * FreeRTOS behind integration/rtos.h.
 *
 * The opaque handle types of rtos.h are FreeRTOS handles cast to and from
 * pointers to incomplete structs.
 */

#include "integration/rtos.h"

#include "integration/heap.h"

#include "tinyprintf.h"

#include <string.h>

static rtos_out_of_memory_t rtos_out_of_memory;

void rtos_set_out_of_memory(
    rtos_out_of_memory_t handler)
{
    rtos_out_of_memory = handler;
}

/**
 * Ends the calling task after an allocation that failed; the other tasks run on
 */
static __attribute__((noreturn)) void rtos_alloc_failed(
    size_t size)
{
    /* Without a handler no configuration loads yet: the firmware itself does not fit */
    configASSERT(rtos_out_of_memory != NULL);
    rtos_out_of_memory(size);
    for (;;) {
        rtos_task_suspend_self();
    }
}

void *rtos_malloc(
    size_t size)
{
    void *block = heap_alloc(size);

    if (block == NULL) {
        rtos_alloc_failed(size);
    }

    /* Startup code does not clear the heap region */
    memset(block, 0, size);
    return block;
}

/* The memory of a task: its control block, and behind it its stack, whose top FreeRTOS aligns itself */
typedef struct {
    StaticTask_t tcb;
    StackType_t stack[];
} rtos_task_memory_t;

static void rtos_task_create(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority)
{
    /* One block, so that no half of a task is left over when the memory runs out */
    rtos_task_memory_t *memory = rtos_malloc(sizeof(rtos_task_memory_t) + stack_words * sizeof(StackType_t));

    /* The handle is the control block. Stored before the task can run, so the task and ISRs never see it unset */
    if (handle != NULL) {
        *handle = (rtos_task_t *) &memory->tcb;
    }
    xTaskCreateStatic(func, name, stack_words, storage, priority, memory->stack, &memory->tcb);
}

rtos_mutex_t *rtos_mutex_create(
    void)
{
    return (rtos_mutex_t *) xSemaphoreCreateMutexStatic(rtos_malloc(sizeof(StaticSemaphore_t)));
}

rtos_recursive_mutex_t *rtos_recursive_mutex_create(
    void)
{
    return (rtos_recursive_mutex_t *) xSemaphoreCreateRecursiveMutexStatic(rtos_malloc(sizeof(StaticSemaphore_t)));
}

rtos_queue_t *rtos_queue_create(
    size_t length,
    size_t item_size)
{
    StaticQueue_t *queue = rtos_malloc(sizeof(StaticQueue_t) + length * item_size);

    return (rtos_queue_t *) xQueueCreateStatic(length, item_size, (uint8_t *) &queue[1], queue);
}

void rtos_task_create_system(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority)
{
    rtos_task_create(handle, func, storage, name, stack_words, priority);
}

void rtos_task_create_module(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *instance,
    const char *type,
    uint16_t stack_words,
    unsigned int priority)
{
    char name[configMAX_TASK_NAME_LEN];

    tfp_snprintf(name, configMAX_TASK_NAME_LEN, "md %s %s", type, instance == NULL ? "-" : instance);
    rtos_task_create(handle, func, storage, name, stack_words, priority);
}

void rtos_task_create_schedule(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    int offset,
    uint16_t stack_words)
{
    char task_name[configMAX_TASK_NAME_LEN];

    configASSERT(offset >= 0 && offset < SYS_ALLOCATION_SC_PRIORITY_COUNT);

    tfp_snprintf(task_name, configMAX_TASK_NAME_LEN, "sc %s", name == NULL ? "-" : name);
    rtos_task_create(handle, func, storage, task_name, stack_words, SYS_ALLOCATION_SC_PRIORITY_BASE + offset);
}
