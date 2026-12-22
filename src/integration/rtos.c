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

static void rtos_task_create(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority)
{
    BaseType_t status;

    /* xTaskCreate() stores the handle before the task can run, so the task and ISRs never see it unset */
    status = xTaskCreate(func, name, stack_words, storage, priority, (TaskHandle_t *) handle);
    configASSERT(status == pdPASS);
}

void *rtos_malloc(
    size_t size)
{
    void *block = heap_alloc(size);

    /* A configuration too large for the heap halts the device: callers have no error path */
    configASSERT(block != NULL);

    /* Startup code does not clear the heap region */
    memset(block, 0, size);
    return block;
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
