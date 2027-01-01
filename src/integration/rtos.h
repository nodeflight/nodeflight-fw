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

#include "integration/gate.h"
#include "integration/heap.h"
#include "integration/kernel_object.h"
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
 * The FreeRTOS handle of a task is the address of its control block. The struct stays incomplete: the control block is
 * kernel memory, see "Tasks" below.
 */
typedef struct rtos_task_s rtos_task_t;

/*
 * The locks and queues of modules: the index of the object, which is kernel memory (integration/kernel_object.h). Each
 * kind has a type of its own, so one does not convert to another. Zeroed storage holds no object.
 */
typedef struct rtos_mutex_s {
    uint16_t index;
} rtos_mutex_t;

typedef struct rtos_recursive_mutex_s {
    uint16_t index;
} rtos_recursive_mutex_t;

typedef struct rtos_queue_s {
    uint16_t index;
} rtos_queue_t;

/*
 * The locks and queues of the core: the object itself, in static memory of the core. No module uses one.
 */
typedef struct rtos_core_mutex_s {
    StaticSemaphore_t memory;
} rtos_core_mutex_t;

typedef struct rtos_core_queue_s {
    StaticQueue_t memory;
} rtos_core_queue_t;

typedef void (*rtos_task_func_t)(void *storage);

/*
 * Functions of FreeRTOS that go through all tasks with the scheduler suspended. No schedule runs meanwhile, whatever the
 * priority of the caller: hundreds of microseconds for the search of the free stacks. A call does not compile. One from a
 * file without this header does not link, see builddef/targets.pbb.
 */
#define RTOS_STALLS_SCHEDULES \
    __attribute__((unavailable("suspends the scheduler for all tasks and stalls the schedules, keep the task handles instead")))

RTOS_STALLS_SCHEDULES UBaseType_t uxTaskGetSystemState(
    TaskStatus_t *const pxTaskStatusArray,
    const UBaseType_t uxArraySize,
    configRUN_TIME_COUNTER_TYPE *const pulTotalRunTime);
RTOS_STALLS_SCHEDULES UBaseType_t uxTaskCallForEachTask(
    TaskStatusCallbackFunction_t pxCallbackFunction,
    void *pvCallbackContext,
    configRUN_TIME_COUNTER_TYPE *const pulTotalRunTime);
RTOS_STALLS_SCHEDULES TaskHandle_t xTaskGetHandle(const char *pcNameToQuery);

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
    heap_init();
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
 * Allocates zeroed memory for the kernel, the core and the drivers, from the heap, which never frees
 *
 * For what a module does not write itself: control blocks, the state and the buffers of a driver, and the lists of the
 * core. A privileged module (`privileged` in its description) has its storage and its buffers here too.
 *
 * An allocation that does not fit, or that comes after rtos_close_alloc(), reports itself, through the handler of
 * rtos_set_out_of_memory(). The caller returns its own error without a text.
 *
 * @param target receives the memory; unchanged when the request fails
 * @return 0, or -1 when the request fails
 */
__attribute__((warn_unused_result)) int rtos_alloc(
    void **target,
    size_t size);

/**
 * As rtos_alloc(), for a small object of the kernel that the calls of a stage use, such as a control block
 *
 * It comes from the pool of heap_alloc_fast() while it fits there, and then from the heap. Not for a buffer of a DMA, nor
 * for what a module writes, privileged or not.
 */
__attribute__((warn_unused_result)) int rtos_alloc_fast(
    void **target,
    size_t size);

/**
 * As rtos_alloc(), for memory that the modules of the stage write: their storage with their task stacks, the
 * values of the parameters, and the stacks of the schedules
 *
 * It lies at the other end of the heap, where the memory of each stage is one block.
 */
__attribute__((warn_unused_result)) int rtos_alloc_stage(
    void **target,
    size_t size);

typedef enum rtos_limit_e {
    /** The heap, also after the pool of rtos_alloc_fast(): the bytes that do not fit */
    RTOS_LIMIT_MEMORY,
    /** The table of kernel objects (integration/kernel_object.h): the entries that it has */
    RTOS_LIMIT_OBJECTS,
    /** The end of the load, see rtos_close_alloc(): the bytes that were asked for */
    RTOS_LIMIT_LOAD
} rtos_limit_t;

/**
 * Reports what an allocation did not fit in, from the task that asked
 *
 * @param count by the limit, see rtos_limit_t
 */
typedef void (*rtos_out_of_memory_t)(
    rtos_limit_t limit,
    size_t count);

/**
 * Sets the handler of a failed allocation. Before, one halts the device
 */
void rtos_set_out_of_memory(rtos_out_of_memory_t handler);

/**
 * Ends the time in which rtos_alloc(), rtos_alloc_fast() and rtos_alloc_stage() give memory: each later request fails.
 * For the end of the load, with or without an error. There is no way back until a restart
 *
 * heap_alloc() does not check this: the batch mode of the simulation, in the native program only, opens its recordings
 * after the load (simulation/sim_batch.h).
 */
void rtos_close_alloc(void);

/**
 * Calls the handler of a failed allocation
 */
void rtos_report_out_of_memory(
    rtos_limit_t limit,
    size_t count);

/*
 * Tasks
 *
 * Stack size and priority come from integration/sys_allocation.h. Each macro
 * stores the task handle in *_handle before the task can run; _handle may be
 * NULL.
 *
 * The control block of a task is an object of the kernel, so it does not lie
 * in the storage of a module: the creation of the task of a module or a
 * schedule allocates it by rtos_alloc_fast(), and only the loader creates one.
 * The caller gives the stack. A system task has both in static memory, so its
 * creation cannot fail.
 */

/**
 * The type of the memory of a task with a stack of _words, control block included
 */
#define RTOS_TASK_MEMORY(_words)   \
    struct {                       \
        StaticTask_t tcb;          \
        StackType_t stack[_words]; \
    }

/**
 * The type of a stack of _words
 */
#define RTOS_TASK_STACK(_words)    \
    struct {                       \
        StackType_t words[_words]; \
    }

/**
 * The type of the stack of a task of the entry SYS_ALLOCATION_MD_<_id>
 */
#define RTOS_TASK_STACK_MODULE(_id) RTOS_TASK_STACK(RTOS_TASK_STACK_WORDS(SYS_ALLOCATION_MD_##_id))

/* The stack words of an entry of integration/sys_allocation.h; the second macro takes the expanded entry apart */
#define RTOS_TASK_STACK_WORDS(...)                       RTOS_TASK_STACK_WORDS_(__VA_ARGS__)
#define RTOS_TASK_STACK_WORDS_(_name, _words, _priority) _words

/**
 * Creates the system task SYS_ALLOCATION_TASK_<_id>, in static memory: each
 * use of the macro runs once
 */
#define RTOS_TASK_SYSTEM(_id, _handle, _func, _storage)                                                          \
    do {                                                                                                         \
        static RTOS_TASK_MEMORY(RTOS_TASK_STACK_WORDS(SYS_ALLOCATION_TASK_##_id)) memory;                        \
        rtos_task_create_system(_handle, &memory.tcb, memory.stack, _func, _storage, SYS_ALLOCATION_TASK_##_id); \
    } while (0)

/* Fails the build unless the array _stack has the size of the entry SYS_ALLOCATION_MD_<_id>; an expression */
#define RTOS_TASK_STACK_CHECK(_id, _stack)                                                          \
    ((void) sizeof(struct {                                                                         \
        _Static_assert(                                                                             \
            sizeof(_stack) == RTOS_TASK_STACK_WORDS(SYS_ALLOCATION_MD_##_id) * sizeof(StackType_t), \
            "stack of another task");                                                               \
        char unused;                                                                                \
    }))

/**
 * Creates the task of module instance _instance (NULL for none) from the
 * entry SYS_ALLOCATION_MD_<_id>, named "md <type> <instance>"
 *
 * @param _stack of the type RTOS_TASK_STACK_MODULE(_id)
 * @return 0, or -1 when the control block does not fit
 */
#define RTOS_TASK_MODULE(_id, _instance, _handle, _stack, _func, _storage) \
    (RTOS_TASK_STACK_CHECK(_id, (_stack)->words),                          \
     rtos_task_create_module(_handle, (_stack)->words, _func, _storage, _instance, SYS_ALLOCATION_MD_##_id))

/**
 * Creates the task of schedule _name at offset _offset in the schedule
 * priority band, named "sc <name>"
 *
 * @param _stack of the type RTOS_TASK_STACK(SYS_ALLOCATION_SC_STACK_WORDS)
 * @return 0, or -1 when the control block does not fit
 */
#define RTOS_TASK_SCHEDULE(_name, _offset, _handle, _stack, _func, _storage) \
    rtos_task_create_schedule(_handle, (_stack)->words, _func, _storage, _name, _offset, SYS_ALLOCATION_SC_STACK_WORDS)

void rtos_task_create_system(
    rtos_task_t **handle,
    StaticTask_t *tcb,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *name,
    uint16_t stack_words,
    unsigned int priority);

__attribute__((warn_unused_result)) int rtos_task_create_module(
    rtos_task_t **handle,
    StackType_t *stack,
    rtos_task_func_t func,
    void *storage,
    const char *instance,
    const char *type,
    uint16_t stack_words,
    unsigned int priority);

__attribute__((warn_unused_result)) int rtos_task_create_schedule(
    rtos_task_t **handle,
    StackType_t *stack,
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
 * Returns the stage whose memory and objects a task is limited to (integration/stage.h), or 0 for a task of the firmware,
 * which has no limit; NULL, before the first task runs, counts as such
 *
 * It is the stage whose memory holds the stack: that of the `mod` or `sch` line, or 0 for a privileged module, whose stack
 * is kernel memory.
 */
static inline uint16_t rtos_task_stage(
    rtos_task_t *task)
{
    return (uint16_t) uxTaskGetTaskNumber(rtos_freertos_task(task));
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
 * Adds 1 to the value of the notification of a kind of a task, and makes it pending. The kind has no bits then
 */
static inline void rtos_task_notify_count(
    rtos_task_t *task,
    rtos_notify_t kind)
{
    xTaskNotifyIndexed(rtos_freertos_task(task), kind, 0, eIncrement);
}

/**
 * As rtos_task_notify_count(), from an ISR. Switches to the task as rtos_task_notify_from_isr()
 */
static inline void rtos_task_notify_count_from_isr(
    rtos_task_t *task,
    rtos_notify_t kind)
{
    BaseType_t should_switch = pdFALSE;
    xTaskNotifyIndexedFromISR(rtos_freertos_task(task), kind, 0, eIncrement, &should_switch);
    portYIELD_FROM_ISR(should_switch);
}

/**
 * An event of a task: bits of its notification RTOS_NOTIFY_EVENT
 *
 * A module gives it to a driver, whose interrupt then runs no code of the
 * module and does not know its storage.
 */
typedef struct rtos_event_s {
    rtos_task_t *task;
    uint32_t bits;
} rtos_event_t;

/**
 * Notifies the task of an event from an ISR, as rtos_task_notify_from_isr()
 */
static inline void rtos_event_notify_from_isr(
    const rtos_event_t *event)
{
    rtos_task_notify_from_isr(event->task, RTOS_NOTIFY_EVENT, event->bits);
}

/** In the result of rtos_task_notify_take(), above the value */
#define RTOS_NOTIFIED (UINT64_C(1) << 32)

/**
 * As rtos_task_notify_wait(), with the value in the result: the kernel does not write to the memory of the caller
 *
 * @return the value, with RTOS_NOTIFIED if notified
 */
uint64_t rtos_task_notify_take(
    rtos_notify_t kind,
    uint32_t clear_on_exit,
    rtos_tick_t timeout);

/** rtos_task_notify_take() in the kernel, see integration/gate.h */
uint64_t rtos_task_notify_take_kernel(
    rtos_notify_t kind,
    uint32_t clear_on_exit,
    rtos_tick_t timeout);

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
    const uint64_t result = rtos_task_notify_take(kind, clear_on_exit, timeout);

    if (value != NULL) {
        *value = (uint32_t) result;
    }
    return (result & RTOS_NOTIFIED) != 0;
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
void rtos_delay(rtos_tick_t ticks);

/** rtos_delay() in the kernel, see integration/gate.h */
void rtos_delay_kernel(rtos_tick_t ticks);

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
 */
static inline void rtos_yield_all(
    void)
{
    unsigned int priority = rtos_task_priority(rtos_task_current());

    vTaskPrioritySet(NULL, tskIDLE_PRIORITY);
    vTaskPrioritySet(NULL, priority);
}

/**
 * Puts the calling task above all others until rtos_priority_restore(), and returns its priority before
 *
 * For the measurements of the driver tests only: a task of the firmware keeps the priority of its allocation.
 */
static inline unsigned int rtos_priority_raise(
    void)
{
    unsigned int priority = rtos_task_priority(rtos_task_current());

    vTaskPrioritySet(NULL, configMAX_PRIORITIES - 1);
    return priority;
}

/**
 * Gives the calling task the priority that rtos_priority_raise() returned
 */
static inline void rtos_priority_restore(
    unsigned int priority)
{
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
 * Mutexes of modules
 *
 * The init functions allocate the object, so only the loader calls them. A failure is reported already, as rtos_alloc().
 */

/**
 * @return 0, or -1 when the mutex does not fit
 */
__attribute__((warn_unused_result)) int rtos_mutex_init(rtos_mutex_t *mutex);

/**
 * Takes a mutex
 *
 * @return true if taken, false on timeout
 */
static inline bool rtos_mutex_take(
    const rtos_mutex_t *mutex,
    rtos_tick_t timeout)
{
    return pdTRUE == xSemaphoreTake((SemaphoreHandle_t) kernel_object_get(mutex->index, KERNEL_OBJECT_MUTEX), timeout);
}

static inline void rtos_mutex_give(
    const rtos_mutex_t *mutex)
{
    xSemaphoreGive((SemaphoreHandle_t) kernel_object_get(mutex->index, KERNEL_OBJECT_MUTEX));
}

/**
 * Initializes a mutex the holder can take again; each take needs its own give
 *
 * @return 0, or -1 when the mutex does not fit
 */
__attribute__((warn_unused_result)) int rtos_recursive_mutex_init(rtos_recursive_mutex_t *mutex);

/**
 * Takes a recursive mutex
 *
 * @return true if taken, false on timeout
 */
static inline bool rtos_recursive_mutex_take(
    const rtos_recursive_mutex_t *mutex,
    rtos_tick_t timeout)
{
    return pdTRUE == xSemaphoreTakeRecursive(
                         (SemaphoreHandle_t) kernel_object_get(mutex->index, KERNEL_OBJECT_RECURSIVE_MUTEX), timeout);
}

static inline void rtos_recursive_mutex_give(
    const rtos_recursive_mutex_t *mutex)
{
    xSemaphoreGiveRecursive((SemaphoreHandle_t) kernel_object_get(mutex->index, KERNEL_OBJECT_RECURSIVE_MUTEX));
}

/*
 * Queues of modules
 *
 * Items are copied in and out.
 */

/**
 * Initializes a queue of length items of item_size bytes, with the room for the items; only the loader calls it
 *
 * @return 0, or -1 when the queue does not fit, reported already, as rtos_alloc()
 */
__attribute__((warn_unused_result)) int rtos_queue_init(
    rtos_queue_t *queue,
    size_t length,
    size_t item_size);

/**
 * Appends an item to a queue
 *
 * @return true if sent, false on timeout
 */
static inline bool rtos_queue_send(
    const rtos_queue_t *queue,
    const void *item,
    rtos_tick_t timeout)
{
    return pdTRUE ==
           xQueueSendToBack((QueueHandle_t) kernel_object_get(queue->index, KERNEL_OBJECT_QUEUE), item, timeout);
}

/**
 * Removes the first item of a queue into *item
 *
 * @return true if received, false on timeout
 */
static inline bool rtos_queue_receive(
    const rtos_queue_t *queue,
    void *item,
    rtos_tick_t timeout)
{
    return pdTRUE == xQueueReceive((QueueHandle_t) kernel_object_get(queue->index, KERNEL_OBJECT_QUEUE), item, timeout);
}

/*
 * Mutexes and queues of the core, as those of modules, in the memory of the caller: the init cannot fail
 */

static inline void rtos_core_mutex_init(
    rtos_core_mutex_t *mutex)
{
    xSemaphoreCreateMutexStatic(&mutex->memory);
}

static inline bool rtos_core_mutex_take(
    rtos_core_mutex_t *mutex,
    rtos_tick_t timeout)
{
    return pdTRUE == xSemaphoreTake((SemaphoreHandle_t) mutex, timeout);
}

static inline void rtos_core_mutex_give(
    rtos_core_mutex_t *mutex)
{
    xSemaphoreGive((SemaphoreHandle_t) mutex);
}

/**
 * @param items room for length items of item_size bytes, for the life of the queue
 */
static inline void rtos_core_queue_init(
    rtos_core_queue_t *queue,
    void *items,
    size_t length,
    size_t item_size)
{
    xQueueCreateStatic(length, item_size, items, &queue->memory);
}

static inline bool rtos_core_queue_send(
    rtos_core_queue_t *queue,
    const void *item,
    rtos_tick_t timeout)
{
    return pdTRUE == xQueueSendToBack((QueueHandle_t) queue, item, timeout);
}

static inline bool rtos_core_queue_receive(
    rtos_core_queue_t *queue,
    void *item,
    rtos_tick_t timeout)
{
    return pdTRUE == xQueueReceive((QueueHandle_t) queue, item, timeout);
}
