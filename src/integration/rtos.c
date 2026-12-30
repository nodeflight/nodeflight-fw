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
#ifdef HEAP_FAULT
/* The loader: the only task that allocates */
static rtos_task_t *rtos_alloc_task;
#endif

void rtos_set_out_of_memory(
    rtos_out_of_memory_t handler)
{
    rtos_out_of_memory = handler;
#ifdef HEAP_FAULT
    rtos_alloc_task = rtos_task_current();
#endif
}

int rtos_alloc(
    void **target,
    size_t size)
{
    void *block;

#ifdef HEAP_FAULT
    /* Nothing allocates before the load, and no other task than the loader */
    configASSERT(rtos_alloc_task != NULL && rtos_task_current() == rtos_alloc_task);
#endif
    block = heap_alloc(size);

    if (block == NULL) {
        /* Without a handler no configuration loads yet: the firmware itself does not fit */
        configASSERT(rtos_out_of_memory != NULL);
        rtos_out_of_memory(size);
        return -1;
    }

    /* Startup code does not clear the heap region */
    memset(block, 0, size);
    *target = block;
    return 0;
}

static void rtos_task_create(
    rtos_task_t **handle,
    StaticTask_t *tcb,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority)
{
    /* The handle is the control block. Stored before the task can run, so the task and ISRs never see it unset */
    if (handle != NULL) {
        *handle = (rtos_task_t *) tcb;
    }
    xTaskCreateStatic(func, name, stack_words, storage, priority, stack, tcb);
}

void rtos_task_create_system(
    rtos_task_t **handle,
    StaticTask_t *tcb,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority)
{
    rtos_task_create(handle, tcb, stack, func, storage, name, stack_words, priority);
}

void rtos_task_create_module_static(
    rtos_task_t **handle,
    StaticTask_t *tcb,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *instance,
    const char *type,
    uint16_t stack_words,
    unsigned int priority)
{
    char name[configMAX_TASK_NAME_LEN];

    tfp_snprintf(name, configMAX_TASK_NAME_LEN, "md %s %s", type, instance == NULL ? "-" : instance);
    rtos_task_create(handle, tcb, stack, func, storage, name, stack_words, priority);
}

int rtos_task_create_module(
    rtos_task_t **handle,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *instance,
    const char *type,
    uint16_t stack_words,
    unsigned int priority)
{
    StaticTask_t *tcb;

    if (rtos_alloc((void **) &tcb, sizeof(*tcb)) < 0) {
        return -1;
    }
    rtos_task_create_module_static(handle, tcb, stack, func, storage, instance, type, stack_words, priority);
    return 0;
}

int rtos_task_create_schedule(
    rtos_task_t **handle,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    int offset,
    uint16_t stack_words)
{
    char task_name[configMAX_TASK_NAME_LEN];
    StaticTask_t *tcb;

    configASSERT(offset >= 0 && offset < SYS_ALLOCATION_SC_PRIORITY_COUNT);

    if (rtos_alloc((void **) &tcb, sizeof(*tcb)) < 0) {
        return -1;
    }

    tfp_snprintf(task_name, configMAX_TASK_NAME_LEN, "sc %s", name == NULL ? "-" : name);
    rtos_task_create(
        handle, tcb, stack, func, storage, task_name, stack_words, SYS_ALLOCATION_SC_PRIORITY_BASE + offset);
    return 0;
}
