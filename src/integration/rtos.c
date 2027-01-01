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

#include "integration/fast_code.h"
#include "integration/heap.h"
#include "integration/stage.h"

#include "tinyprintf.h"

#include <string.h>

_Static_assert(
    SYS_ALLOCATION_SENSOR_PRIORITY < configMAX_PRIORITIES,
    "priorities of FreeRTOSConfig.h");

/* The shared code relies on both, on each target (docs/implementation/shared_code.md) */
_Static_assert(
    sizeof(int) == sizeof(int32_t),
    "int must have 32 bits");
_Static_assert(
    __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__,
    "the target must be little-endian");

static rtos_out_of_memory_t rtos_out_of_memory;
/* The load has ended: no request is granted any more */
static bool rtos_alloc_closed;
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

void rtos_close_alloc(
    void)
{
    rtos_alloc_closed = true;
}

void rtos_report_out_of_memory(
    rtos_limit_t limit,
    size_t count)
{
    /* Without a handler no configuration loads yet: the firmware itself does not fit */
    configASSERT(rtos_out_of_memory != NULL);
    rtos_out_of_memory(limit, count);
}

static int rtos_alloc_from(
    void *(*alloc)(size_t size),
    void **target,
    size_t size)
{
    void *block;

    if (rtos_alloc_closed) {
        rtos_report_out_of_memory(RTOS_LIMIT_LOAD, size);
        return -1;
    }

#ifdef HEAP_FAULT
    /* Nothing allocates before the load, and no other task than the loader */
    configASSERT(rtos_alloc_task != NULL && rtos_task_current() == rtos_alloc_task);
#endif
    block = alloc(size);

    if (block == NULL) {
        rtos_report_out_of_memory(RTOS_LIMIT_MEMORY, size);
        return -1;
    }

    /* Startup code does not clear the heap region */
    memset(block, 0, size);
    *target = block;
    return 0;
}

int rtos_alloc(
    void **target,
    size_t size)
{
    return rtos_alloc_from(heap_alloc, target, size);
}

int rtos_alloc_fast(
    void **target,
    size_t size)
{
    return rtos_alloc_from(heap_alloc_fast, target, size);
}

int rtos_alloc_stage(
    void **target,
    size_t size)
{
    return rtos_alloc_from(heap_alloc_stage, target, size);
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

void rtos_delay(
    rtos_tick_t ticks)
{
    if (gate_has_kernel_rights()) {
        rtos_delay_kernel(ticks);
        return;
    }
    gate_call(GATE_RTOS_DELAY, ticks, 0, 0, 0);
}

void rtos_delay_kernel(
    rtos_tick_t ticks)
{
    vTaskDelay(ticks);
}

FAST_CODE uint64_t rtos_task_notify_take(
    rtos_notify_t kind,
    uint32_t clear_on_exit,
    rtos_tick_t timeout)
{
    if (gate_has_kernel_rights()) {
        return rtos_task_notify_take_kernel(kind, clear_on_exit, timeout);
    }
    return gate_call(GATE_RTOS_TASK_NOTIFY_TAKE, kind, clear_on_exit, timeout, 0);
}

FAST_CODE uint64_t rtos_task_notify_take_kernel(
    rtos_notify_t kind,
    uint32_t clear_on_exit,
    rtos_tick_t timeout)
{
    uint32_t value;
    const BaseType_t notified = xTaskNotifyWaitIndexed(kind, 0, clear_on_exit, &value, timeout);

    return value | (notified == pdTRUE ? RTOS_NOTIFIED : 0);
}

/**
 * As rtos_task_create(), for a task of the configuration, with its control block, and its gate if the stack is that of a
 * stage
 *
 * @return 0, or -1 when they do not fit
 */
static int rtos_task_create_staged(
    rtos_task_t **handle,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority)
{
    const uint16_t stage = stage_get_by_address(stack);
    StaticTask_t *tcb;
    gate_t *gate = NULL;

    if (rtos_alloc_fast((void **) &tcb, sizeof(*tcb)) < 0) {
        return -1;
    }
    if (stage != 0 && gate_create(&gate, stack, stack_words) < 0) {
        return -1;
    }

    /* The task has its stage and its gate before it runs */
    vTaskSuspendAll();
    rtos_task_create(handle, tcb, stack, func, storage, name, stack_words, priority);
    vTaskSetTaskNumber((TaskHandle_t) tcb, stage);
    if (gate != NULL) {
        gate_attach(tcb, gate);
    }
    xTaskResumeAll();
    return 0;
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
    char task_name[configMAX_TASK_NAME_LEN];

    tfp_snprintf(task_name, configMAX_TASK_NAME_LEN, "md %s %s", type, instance == NULL ? "-" : instance);
    return rtos_task_create_staged(handle, stack, func, storage, task_name, stack_words, priority);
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

    configASSERT(offset >= 0 && offset < SYS_ALLOCATION_SC_PRIORITY_COUNT);

    tfp_snprintf(task_name, configMAX_TASK_NAME_LEN, "sc %s", name == NULL ? "-" : name);
    return rtos_task_create_staged(
        handle, stack, func, storage, task_name, stack_words, SYS_ALLOCATION_SC_PRIORITY_BASE + offset);
}

int rtos_mutex_init(
    rtos_mutex_t *mutex)
{
    StaticSemaphore_t *memory = kernel_object_add(KERNEL_OBJECT_MUTEX, sizeof(*memory), &mutex->index);

    if (memory == NULL) {
        return -1;
    }
    xSemaphoreCreateMutexStatic(memory);
    return 0;
}

int rtos_recursive_mutex_init(
    rtos_recursive_mutex_t *mutex)
{
    StaticSemaphore_t *memory = kernel_object_add(KERNEL_OBJECT_RECURSIVE_MUTEX, sizeof(*memory), &mutex->index);

    if (memory == NULL) {
        return -1;
    }
    xSemaphoreCreateRecursiveMutexStatic(memory);
    return 0;
}

int rtos_queue_init(
    rtos_queue_t *queue,
    size_t length,
    size_t item_size)
{
    /* The items follow the control block */
    StaticQueue_t *memory = kernel_object_add(KERNEL_OBJECT_QUEUE, sizeof(*memory) + length * item_size, &queue->index);

    if (memory == NULL) {
        return -1;
    }
    xQueueCreateStatic(length, item_size, (uint8_t *) &memory[1], memory);
    return 0;
}
