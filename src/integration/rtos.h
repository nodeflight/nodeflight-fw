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
 * RTOS access for the core, src/lib and modules without direct hardware
 * access.
 *
 * Handles are opaque pointers; ticks are FreeRTOS ticks. The functions
 * that run at run time are static inline over FreeRTOS, so a call compiles
 * to the FreeRTOS call without an extra stack frame. Drivers and ISR code
 * that call FreeRTOS directly convert handles with rtos_freertos_task().
 */

#pragma once

#include "integration/sys_allocation.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Tick count or timeout in ticks
 *
 * 32 bits on STM32; 64 bits on native, where the POSIX port of FreeRTOS
 * ignores configTICK_TYPE_WIDTH_IN_BITS.
 */
typedef TickType_t rtos_tick_t;

/**
 * Timeout that never expires
 */
#define RTOS_WAIT_FOREVER portMAX_DELAY

/*
 * The handle types are FreeRTOS handles cast to and from pointers to
 * incomplete structs, so a handle of one kind does not convert to another.
 */
typedef struct rtos_task_s rtos_task_t;
typedef struct rtos_mutex_s rtos_mutex_t;
typedef struct rtos_recursive_mutex_s rtos_recursive_mutex_t;
typedef struct rtos_queue_s rtos_queue_t;

typedef void (*rtos_task_func_t)(
    void *storage);

/*
 * Conversion to FreeRTOS
 */

/**
 * Returns the FreeRTOS handle of a task
 */
static inline TaskHandle_t rtos_freertos_task(
    rtos_task_t *task)
{
    return (TaskHandle_t) task;
}

/*
 * System
 */

/**
 * Prepares the heap; runs before any allocation
 */
static inline void rtos_init(
    void)
{
    vPortInitialiseBlocks();
}

/**
 * Starts the scheduler; returns only if the scheduler cannot start
 */
static inline void rtos_start(
    void)
{
    vTaskStartScheduler();
}

/**
 * Halts the device when _cond is false
 */
#define RTOS_ASSERT(_cond) configASSERT(_cond)

/**
 * Returns the CPU clock frequency in Hz
 */
static inline uint32_t rtos_cpu_clock_hz(
    void)
{
    return configCPU_CLOCK_HZ;
}

/*
 * Allocation
 */

/**
 * Allocates zeroed memory from the heap
 *
 * Never returns NULL: an exhausted heap halts the device. Memory is never
 * freed.
 */
void *rtos_malloc(
    size_t size);

/*
 * Tasks
 *
 * Stack size and priority come from integration/sys_allocation.h. Each macro
 * stores the task handle in *_handle before the task can run; _handle may be
 * NULL. A task that cannot be created halts the device.
 */

/**
 * Creates the system task SYS_ALLOCATION_TASK_<_id>
 */
#define RTOS_TASK_SYSTEM(_id, _handle, _func, _storage) \
    rtos_task_create_system(_handle, _func, _storage, SYS_ALLOCATION_TASK_ ## _id)

/**
 * Creates the task of module instance _instance (NULL for none) from the
 * entry SYS_ALLOCATION_MD_<_id>, named "md <type> <instance>"
 */
#define RTOS_TASK_MODULE(_id, _instance, _handle, _func, _storage) \
    rtos_task_create_module(_handle, _func, _storage, _instance, SYS_ALLOCATION_MD_ ## _id)

/**
 * Creates the task of schedule _name at offset _offset in the schedule
 * priority band, named "sc <name>"
 */
#define RTOS_TASK_SCHEDULE(_name, _offset, _handle, _func, _storage) \
    rtos_task_create_schedule(_handle, _func, _storage, _name, _offset, SYS_ALLOCATION_SC_STACK_WORDS)

void rtos_task_create_system(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority);

void rtos_task_create_module(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *instance,
    const char *type,
    uint16_t stack_words,
    unsigned int priority);

void rtos_task_create_schedule(
    rtos_task_t **handle,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    int offset,
    uint16_t stack_words);

/**
 * Returns the handle of the calling task
 */
static inline rtos_task_t *rtos_task_current(
    void)
{
    return (rtos_task_t *) xTaskGetCurrentTaskHandle();
}

/**
 * Returns the name of a task
 */
static inline const char *rtos_task_name(
    rtos_task_t *task)
{
    return pcTaskGetName(rtos_freertos_task(task));
}

/**
 * Suspends the calling task with no way to resume it
 */
static inline void rtos_task_suspend_self(
    void)
{
    vTaskSuspend(NULL);
}

/*
 * Task notification
 */

/**
 * Sets bits in the notification value of a task
 */
static inline void rtos_task_notify(
    rtos_task_t *task,
    uint32_t bits)
{
    xTaskNotify(rtos_freertos_task(task), bits, eSetBits);
}

/**
 * Sets bits in the notification value of a task from an ISR, and switches to
 * the task on ISR exit if it has a higher priority than the interrupted one
 */
static inline void rtos_task_notify_from_isr(
    rtos_task_t *task,
    uint32_t bits)
{
    BaseType_t should_switch = pdFALSE;
    xTaskNotifyFromISR(rtos_freertos_task(task), bits, eSetBits, &should_switch);
    portYIELD_FROM_ISR(should_switch);
}

/**
 * Waits for a notification of the calling task
 *
 * Stores the notification value in *value, then clears the bits clear_on_exit
 * in it.
 *
 * @return true if notified, false on timeout
 */
static inline bool rtos_task_notify_wait(
    uint32_t clear_on_exit,
    uint32_t *value,
    rtos_tick_t timeout)
{
    return pdTRUE == xTaskNotifyWait(0, clear_on_exit, value, timeout);
}

/**
 * Clears bits in the notification value of the calling task
 */
static inline void rtos_task_notify_clear(
    uint32_t bits)
{
    ulTaskNotifyValueClear(NULL, bits);
}

/*
 * Ticks
 */

/**
 * Returns the number of ticks since the scheduler started
 */
static inline rtos_tick_t rtos_tick_count(
    void)
{
    return xTaskGetTickCount();
}

/**
 * Converts milliseconds to ticks
 */
static inline rtos_tick_t rtos_ms_to_ticks(
    uint32_t ms)
{
    return pdMS_TO_TICKS(ms);
}

/**
 * Converts ticks to milliseconds, modulo 2^32
 */
static inline uint32_t rtos_ticks_to_ms(
    rtos_tick_t ticks)
{
    /* A tick rate that does not divide 1000 would need a 64-bit division here */
    _Static_assert(1000 % configTICK_RATE_HZ == 0, "configTICK_RATE_HZ must divide 1000");
    return (uint32_t) ticks * (1000u / configTICK_RATE_HZ);
}

/**
 * Blocks the calling task for a number of ticks
 */
static inline void rtos_delay(
    rtos_tick_t ticks)
{
    vTaskDelay(ticks);
}

/*
 * Critical sections
 */

/**
 * Disables interrupts and task switches; nests
 */
static inline void rtos_critical_enter(
    void)
{
    taskENTER_CRITICAL();
}

/**
 * Leaves the critical section of rtos_critical_enter()
 */
static inline void rtos_critical_exit(
    void)
{
    taskEXIT_CRITICAL();
}

/*
 * Mutexes
 *
 * A mutex that cannot be created halts the device.
 */

static inline rtos_mutex_t *rtos_mutex_create(
    void)
{
    SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
    configASSERT(mutex != NULL);
    return (rtos_mutex_t *) mutex;
}

/**
 * Takes a mutex
 *
 * @return true if taken, false on timeout
 */
static inline bool rtos_mutex_take(
    rtos_mutex_t *mutex,
    rtos_tick_t timeout)
{
    return pdTRUE == xSemaphoreTake((SemaphoreHandle_t) mutex, timeout);
}

static inline void rtos_mutex_give(
    rtos_mutex_t *mutex)
{
    xSemaphoreGive((SemaphoreHandle_t) mutex);
}

/**
 * Creates a mutex the holder can take again; each take needs its own give
 */
static inline rtos_recursive_mutex_t *rtos_recursive_mutex_create(
    void)
{
    SemaphoreHandle_t mutex = xSemaphoreCreateRecursiveMutex();
    configASSERT(mutex != NULL);
    return (rtos_recursive_mutex_t *) mutex;
}

/**
 * Takes a recursive mutex
 *
 * @return true if taken, false on timeout
 */
static inline bool rtos_recursive_mutex_take(
    rtos_recursive_mutex_t *mutex,
    rtos_tick_t timeout)
{
    return pdTRUE == xSemaphoreTakeRecursive((SemaphoreHandle_t) mutex, timeout);
}

static inline void rtos_recursive_mutex_give(
    rtos_recursive_mutex_t *mutex)
{
    xSemaphoreGiveRecursive((SemaphoreHandle_t) mutex);
}

/*
 * Queues
 *
 * Items are copied in and out. A queue that cannot be created halts the
 * device.
 */

static inline rtos_queue_t *rtos_queue_create(
    size_t length,
    size_t item_size)
{
    QueueHandle_t queue = xQueueCreate(length, item_size);
    configASSERT(queue != NULL);
    return (rtos_queue_t *) queue;
}

/**
 * Appends an item to a queue
 *
 * @return true if sent, false on timeout
 */
static inline bool rtos_queue_send(
    rtos_queue_t *queue,
    const void *item,
    rtos_tick_t timeout)
{
    return pdTRUE == xQueueSendToBack((QueueHandle_t) queue, item, timeout);
}

/**
 * Removes the first item of a queue into *item
 *
 * @return true if received, false on timeout
 */
static inline bool rtos_queue_receive(
    rtos_queue_t *queue,
    void *item,
    rtos_tick_t timeout)
{
    return pdTRUE == xQueueReceive((QueueHandle_t) queue, item, timeout);
}
