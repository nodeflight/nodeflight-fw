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

#include "integration/rtos_time.h"
#include "integration/sys_allocation.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Word exclusives (LDREX/STREX) exist on ARMv7-M, ARMv8-M Mainline and Baseline; ARMv6-M and the host have none. The
 * host uses <stdatomic.h>. On ARMv6-M, libatomic-fallback.a of ATfE implements __atomic_fetch_add_4 as a plain
 * ldr/adds/str, which is not atomic, so <stdatomic.h> loses counts there and a critical section is used instead. */
#if defined(__ARM_FEATURE_LDREX) && (__ARM_FEATURE_LDREX & 0x4)
#define RTOS_ATOMIC_EXCLUSIVE 1
#include "cmsis_compiler.h"
#elif !defined(__arm__)
#define RTOS_ATOMIC_STDATOMIC 1
#include <stdatomic.h>
#endif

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

typedef void (*rtos_task_func_t)(void *storage);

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
 * Never returns NULL. If the memory does not fit, the function does not
 * return: it calls the handler of rtos_set_out_of_memory(), then suspends the
 * calling task for good, while the other tasks run on. So call it with no lock
 * held, and before other tasks can reach an object that is not complete.
 * Memory is never freed.
 */
void *rtos_malloc(size_t size);

/**
 * Reports an allocation of size bytes that failed, from the task that asked
 *
 * Allocates nothing itself. The task is suspended when it returns.
 */
typedef void (*rtos_out_of_memory_t)(size_t size);

/**
 * Sets the handler of a failed allocation. Before, one halts the device
 */
void rtos_set_out_of_memory(rtos_out_of_memory_t handler);

/*
 * Tasks
 *
 * Stack size and priority come from integration/sys_allocation.h. Each macro
 * stores the task handle in *_handle before the task can run; _handle may be
 * NULL. A task takes its memory with rtos_malloc().
 */

/**
 * Creates the system task SYS_ALLOCATION_TASK_<_id>
 */
#define RTOS_TASK_SYSTEM(_id, _handle, _func, _storage) \
    rtos_task_create_system(_handle, _func, _storage, SYS_ALLOCATION_TASK_##_id)

/**
 * Creates the task of module instance _instance (NULL for none) from the
 * entry SYS_ALLOCATION_MD_<_id>, named "md <type> <instance>"
 */
#define RTOS_TASK_MODULE(_id, _instance, _handle, _func, _storage) \
    rtos_task_create_module(_handle, _func, _storage, _instance, SYS_ALLOCATION_MD_##_id)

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
 * Stops the compiler from moving a memory access across this point. The cores are single, so task and ISR
 * observe each other's stores in program order and no hardware barrier is needed
 */
static inline void rtos_compiler_barrier(
    void)
{
    __asm__ volatile("" ::: "memory");
}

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
 * Returns the priority that a task was created with
 */
static inline unsigned int rtos_task_priority(
    rtos_task_t *task)
{
    TaskStatus_t status;

    /* Any state but eInvalid skips the search for the state of the task */
    vTaskGetInfo(rtos_freertos_task(task), &status, pdFALSE, eReady);
    return (unsigned int) status.uxBasePriority;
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
 *
 * Each task has one notification per waiter kind, with a value and a pending
 * state of its own. A wait ends only on a notification of its own kind, and
 * leaves the value and pending state of the other kinds alone. A wait ends on
 * the pending state, not on bits: a notification that a wait of another kind
 * took in a shared notification would leave its bits set, and the next wait of
 * its own kind would block until its timeout.
 *
 * A task waits on one kind at a time, but may use several drivers of a kind,
 * such as two serial ports. A notification of one of them can end a wait for
 * the other, or arrive after its wait ended and end the next wait early.
 * Waiters of RTOS_NOTIFY_DRIVER and RTOS_NOTIFY_RX therefore check the state
 * of their own driver before and after each wait, and the bits carry no
 * information.
 */

/**
 * Waiter kind, and index of its notification in every task
 */
typedef enum {
    /* Events of the main loop of a task, such as a schedule trigger; bits defined by the task */
    RTOS_NOTIFY_EVENT,
    /* End of a driver operation that the task started: SPI transfer, serial transmission */
    RTOS_NOTIFY_DRIVER,
    /* Data received on a serial interface that the task reads */
    RTOS_NOTIFY_RX,
    /* End of a job that another task runs for the task; bits defined by the job */
    RTOS_NOTIFY_JOB,
    RTOS_NOTIFY_COUNT
} rtos_notify_t;

_Static_assert(
    RTOS_NOTIFY_COUNT == configTASK_NOTIFICATION_ARRAY_ENTRIES,
    "configTASK_NOTIFICATION_ARRAY_ENTRIES must equal RTOS_NOTIFY_COUNT");

/**
 * Sets bits in the notification of a kind of a task, and makes it pending
 */
static inline void rtos_task_notify(
    rtos_task_t *task,
    rtos_notify_t kind,
    uint32_t bits)
{
    xTaskNotifyIndexed(rtos_freertos_task(task), kind, bits, eSetBits);
}

/**
 * Sets bits in the notification of a kind of a task from an ISR, and makes it
 * pending. Switches to the task on ISR exit if it has a higher priority than
 * the interrupted one
 */
static inline void rtos_task_notify_from_isr(
    rtos_task_t *task,
    rtos_notify_t kind,
    uint32_t bits)
{
    BaseType_t should_switch = pdFALSE;
    xTaskNotifyIndexedFromISR(rtos_freertos_task(task), kind, bits, eSetBits, &should_switch);
    portYIELD_FROM_ISR(should_switch);
}

/**
 * Waits for the notification of a kind of the calling task to be pending
 *
 * Stores the value of the notification in *value if value is not NULL, also
 * on timeout. If notified, clears the pending state and the bits clear_on_exit
 * of the value.
 *
 * @return true if notified, false on timeout
 */
static inline bool rtos_task_notify_wait(
    rtos_notify_t kind,
    uint32_t clear_on_exit,
    uint32_t *value,
    rtos_tick_t timeout)
{
    return pdTRUE == xTaskNotifyWaitIndexed(kind, 0, clear_on_exit, value, timeout);
}

/**
 * Clears bits in the notification of a kind of the calling task; leaves the
 * pending state
 */
static inline void rtos_task_notify_clear(
    rtos_notify_t kind,
    uint32_t bits)
{
    ulTaskNotifyValueClearIndexed(NULL, kind, bits);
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

/**
 * Lets the other ready tasks of the priority of the calling task run first
 */
static inline void rtos_yield(
    void)
{
    taskYIELD();
}

/**
 * Lets every other task run until it waits, also those of lower priority than the calling task
 *
 * Needs INCLUDE_vTaskPrioritySet, which only the native target sets
 */
static inline void rtos_yield_all(
    void)
{
    unsigned int priority = rtos_task_priority(rtos_task_current());

    vTaskPrioritySet(NULL, tskIDLE_PRIORITY);
    vTaskPrioritySet(NULL, priority);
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
 * Atomic counters
 */

/**
 * Word that tasks and interrupt handlers update without a critical section
 *
 * A struct, so that `++` and assignment do not compile; access goes through the rtos_atomic_u32_*() functions. The
 * functions order the access to the word only, not other memory.
 *
 * The mechanism depends on the target:
 * - Cores with word exclusives (ARMv7-M, ARMv8-M): add is an LDREX/STREX loop that retries a failed store.
 * - Other Arm cores (ARMv6-M): add runs in a critical section, atomic against tasks and interrupts of the RTOS.
 * - The host: C11 atomics with relaxed ordering, atomic across host threads as well.
 */
typedef struct {
#ifdef RTOS_ATOMIC_STDATOMIC
    _Atomic uint32_t value;
#else
    volatile uint32_t value;
#endif
} rtos_atomic_u32_t;

/**
 * Reads the word
 *
 * An aligned word read is atomic.
 */
static inline uint32_t rtos_atomic_u32_load(
    const rtos_atomic_u32_t *a)
{
#ifdef RTOS_ATOMIC_STDATOMIC
    return atomic_load_explicit(&a->value, memory_order_relaxed);
#else
    return a->value;
#endif
}

/**
 * Writes the word
 *
 * An aligned word write is atomic.
 */
static inline void rtos_atomic_u32_store(
    rtos_atomic_u32_t *a,
    uint32_t v)
{
#ifdef RTOS_ATOMIC_STDATOMIC
    atomic_store_explicit(&a->value, v, memory_order_relaxed);
#else
    a->value = v;
#endif
}

/**
 * Adds v to the word, wrapping at 2^32, and returns the new value
 */
static inline uint32_t rtos_atomic_u32_add(
    rtos_atomic_u32_t *a,
    uint32_t v)
{
    uint32_t n;

#if defined(RTOS_ATOMIC_EXCLUSIVE)
    /* The core is single, so no barrier is needed: an exception between the load and the store clears the exclusive
     * monitor, the store fails, and the loop runs again */
    do {
        n = __LDREXW(&a->value) + v;
    } while (__STREXW(n, &a->value) != 0U);
#elif defined(RTOS_ATOMIC_STDATOMIC)
    n = atomic_fetch_add_explicit(&a->value, v, memory_order_relaxed) + v;
#else
    rtos_critical_enter();
    n = a->value + v;
    a->value = n;
    rtos_critical_exit();
#endif
    return n;
}

/*
 * Mutexes
 *
 * A mutex takes its memory with rtos_malloc().
 */

rtos_mutex_t *rtos_mutex_create(void);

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
rtos_recursive_mutex_t *rtos_recursive_mutex_create(void);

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
 * Items are copied in and out. A queue takes its memory with rtos_malloc().
 */

rtos_queue_t *rtos_queue_create(
    size_t length,
    size_t item_size);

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
