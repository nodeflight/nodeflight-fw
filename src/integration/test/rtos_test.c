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
 * Checks that the task notifications of integration/rtos.h keep the waiter kinds apart: a notification of one kind
 * neither ends nor clears a wait of another, and stays pending for a wait of its own kind. The tests run in a task of
 * the RTOS; a notifier task of higher priority notifies the test task while it waits. Elapsed times are checked as
 * lower bounds only, which the kernel guarantees on a loaded host as well. Also checks the memory of the RTOS, and the
 * handles of locks and queues.
 */

#include "integration/rtos.h"
#include "integration/kernel_object.h"
#include "integration/stage.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* Above the test task, so the notifier runs as soon as it is created and the test task waits after its delay */
#define RTOS_TEST_NOTIFIER_PRIORITY    2
#define RTOS_TEST_NOTIFIER_STACK_WORDS 1024

#define RTOS_TEST_TIMEOUT_TICKS 20
#define RTOS_TEST_DELAY_TICKS   5

typedef struct rtos_test_notifier_s rtos_test_notifier_t;

struct rtos_test_notifier_s {
    rtos_task_t *target;
    rtos_notify_t kind;
    uint32_t bits;
};

/* Read by a notifier task once, right after its creation */
static rtos_test_notifier_t rtos_test_notifier;

static void rtos_test_notifier_task(
    void *storage)
{
    const rtos_test_notifier_t *notifier = storage;

    rtos_delay(RTOS_TEST_DELAY_TICKS);
    rtos_task_notify(notifier->target, notifier->kind, notifier->bits);
    rtos_task_suspend_self();
}

typedef RTOS_TASK_MEMORY(RTOS_TEST_NOTIFIER_STACK_WORDS) rtos_test_task_memory_t;

/* Notifies the calling task after RTOS_TEST_DELAY_TICKS, from a task of its own */
static void rtos_test_notify_later(
    rtos_notify_t kind,
    uint32_t bits)
{
    rtos_test_notifier = (rtos_test_notifier_t) {
        .target = rtos_task_current(),
        .kind = kind,
        .bits = bits,
    };
    rtos_test_task_memory_t *memory = test_alloc(sizeof(rtos_test_task_memory_t));

    rtos_task_create_system(
        NULL,
        &memory->tcb,
        memory->stack,
        rtos_test_notifier_task,
        &rtos_test_notifier,
        "notifier",
        RTOS_TEST_NOTIFIER_STACK_WORDS,
        RTOS_TEST_NOTIFIER_PRIORITY);
}

/* A notification of RX does not end a wait of JOB, as one of usb_vcp ended the wait for an SD job */
TEST rtos_test_other_kind_does_not_end_wait(
    void)
{
    uint32_t value = 0;
    rtos_tick_t start = rtos_tick_count();

    rtos_test_notify_later(RTOS_NOTIFY_RX, 0x5);
    ASSERT_FALSE(rtos_task_notify_wait(RTOS_NOTIFY_JOB, UINT32_MAX, &value, RTOS_TEST_TIMEOUT_TICKS));
    ASSERT_EQ_FMT(0u, value, "0x%x");
    ASSERT(rtos_tick_count() - start >= RTOS_TEST_TIMEOUT_TICKS);

    /* The RX notification stays pending, with its bits, for the RX waiter */
    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_RX, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0x5u, value, "0x%x");
    ASSERT_FALSE(rtos_task_notify_wait(RTOS_NOTIFY_RX, UINT32_MAX, &value, 0));
    PASS();
}

/* A pending EVENT notification does not end a wait of DRIVER early, and that wait does not take or clear it */
TEST rtos_test_wait_leaves_other_kind(
    void)
{
    uint32_t value = 0;
    rtos_tick_t start;

    rtos_task_notify(rtos_task_current(), RTOS_NOTIFY_EVENT, 0x3);

    start = rtos_tick_count();
    rtos_test_notify_later(RTOS_NOTIFY_DRIVER, 0x8);
    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, UINT32_MAX, &value, RTOS_WAIT_FOREVER));
    ASSERT_EQ_FMT(0x8u, value, "0x%x");
    ASSERT(rtos_tick_count() - start >= RTOS_TEST_DELAY_TICKS);

    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0x3u, value, "0x%x");
    ASSERT_FALSE(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, 0));
    PASS();
}

/* Clearing the bits of one kind leaves the bits of another, and the pending state of both */
TEST rtos_test_clear_leaves_other_kind(
    void)
{
    uint32_t value = 0;

    rtos_task_notify(rtos_task_current(), RTOS_NOTIFY_EVENT, 0x1);
    rtos_task_notify(rtos_task_current(), RTOS_NOTIFY_JOB, 0x1);
    rtos_task_notify_clear(RTOS_NOTIFY_JOB, UINT32_MAX);

    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0x1u, value, "0x%x");
    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_JOB, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0u, value, "0x%x");
    PASS();
}

TEST rtos_test_atomic_u32_basic(
    void)
{
    rtos_atomic_u32_t a = {0};

    ASSERT_EQ(0, rtos_atomic_u32_load(&a));
    rtos_atomic_u32_store(&a, 5);
    ASSERT_EQ(5, rtos_atomic_u32_load(&a));
    ASSERT_EQ(6, rtos_atomic_u32_add(&a, 1));
    ASSERT_EQ(10, rtos_atomic_u32_add(&a, 4));
    ASSERT_EQ(10, rtos_atomic_u32_load(&a));
    PASS();
}

TEST rtos_test_atomic_u32_wrap(
    void)
{
    rtos_atomic_u32_t a = {UINT32_MAX};

    ASSERT_EQ(0, rtos_atomic_u32_add(&a, 1));
    ASSERT_EQ(0, rtos_atomic_u32_load(&a));
    rtos_atomic_u32_store(&a, UINT32_MAX - 1);
    ASSERT_EQ(2, rtos_atomic_u32_add(&a, 4));
    PASS();
}

/* Two tasks of the same priority, time-sliced by the tick, are preempted in the middle of the adds */
#define RTOS_TEST_ATOMIC_ADDS 100000

static rtos_atomic_u32_t rtos_test_atomic_hammer;

static void rtos_test_atomic_task(
    void *storage)
{
    const rtos_test_notifier_t *notifier = storage;

    for (int i = 0; i < RTOS_TEST_ATOMIC_ADDS; i++) {
        rtos_atomic_u32_add(&rtos_test_atomic_hammer, 1);
    }
    rtos_task_notify(notifier->target, notifier->kind, notifier->bits);
    rtos_task_suspend_self();
}

TEST rtos_test_atomic_u32_tasks(
    void)
{
    static rtos_test_notifier_t done[2];
    static rtos_test_task_memory_t memory[2];
    uint32_t seen = 0;
    uint32_t value;

    rtos_atomic_u32_store(&rtos_test_atomic_hammer, 0);
    for (int i = 0; i < 2; i++) {
        done[i] = (rtos_test_notifier_t) {.target = rtos_task_current(), .kind = RTOS_NOTIFY_EVENT, .bits = 1u << i};
        rtos_task_create_system(
            NULL,
            &memory[i].tcb,
            memory[i].stack,
            rtos_test_atomic_task,
            &done[i],
            "atomic",
            RTOS_TEST_NOTIFIER_STACK_WORDS,
            RTOS_TEST_NOTIFIER_PRIORITY);
    }
    while (seen != 0x3) {
        ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, RTOS_WAIT_FOREVER));
        seen |= value;
    }
    ASSERT_EQ(2 * RTOS_TEST_ATOMIC_ADDS, rtos_atomic_u32_load(&rtos_test_atomic_hammer));
    PASS();
}

#ifdef RTOS_ATOMIC_STDATOMIC
/* The host branch is atomic across plain threads, which run in parallel on the host */
static void *rtos_test_atomic_thread(
    void *arg)
{
    (void) arg;
    for (int i = 0; i < RTOS_TEST_ATOMIC_ADDS; i++) {
        rtos_atomic_u32_add(&rtos_test_atomic_hammer, 1);
    }
    return NULL;
}

TEST rtos_test_atomic_u32_threads(
    void)
{
    pthread_t threads[2];

    rtos_atomic_u32_store(&rtos_test_atomic_hammer, 0);
    for (int i = 0; i < 2; i++) {
        ASSERT_EQ(0, pthread_create(&threads[i], NULL, rtos_test_atomic_thread, NULL));
    }
    for (int i = 0; i < 2; i++) {
        pthread_join(threads[i], NULL);
    }
    ASSERT_EQ(2 * RTOS_TEST_ATOMIC_ADDS, rtos_atomic_u32_load(&rtos_test_atomic_hammer));
    PASS();
}
#endif

/* At least the time asked for, by a clock that the wait does not read */
TEST rtos_test_busy_wait(
    void)
{
    static const uint32_t waits_us[] = {0, 1, 2, 10, 500};

    for (size_t i = 0; i < sizeof(waits_us) / sizeof(waits_us[0]); i++) {
        for (int n = 0; n < 100; n++) {
            struct timespec start;
            struct timespec end;

            clock_gettime(CLOCK_MONOTONIC, &start);
            rtos_busy_wait_us(waits_us[i]);
            clock_gettime(CLOCK_MONOTONIC, &end);
            ASSERT(
                (end.tv_sec - start.tv_sec) * INT64_C(1000000000) + end.tv_nsec - start.tv_nsec >=
                waits_us[i] * INT64_C(1000));
        }
    }
    PASS();
}

static rtos_limit_t rtos_test_limit;
static size_t rtos_test_missing;

static void rtos_test_out_of_memory(
    rtos_limit_t limit,
    size_t count)
{
    rtos_test_limit = limit;
    rtos_test_missing = count;
}

static void rtos_test_idle_task(
    void *storage)
{
    rtos_task_suspend_self();
}

/* Above the test task: it runs before its creation returns */
static void rtos_test_stage_task(
    void *storage)
{
    uint16_t *seen = storage;

    *seen = rtos_task_stage(rtos_task_current());
    rtos_task_suspend_self();
}

/* The control block comes from the heap, not from the memory of the caller */
TEST rtos_test_task_control_block(
    void)
{
    static RTOS_TASK_STACK_MODULE(CRSF) stack;
    static RTOS_TASK_STACK(SYS_ALLOCATION_SC_STACK_WORDS) sc_stack;
    uint32_t usage = heap_get_usage();
    rtos_task_t *task = NULL;

    ASSERT_EQ(0, RTOS_TASK_MODULE(CRSF, "rx", &task, &stack, rtos_test_idle_task, NULL));
    ASSERT_STR_EQ("md crsf rx", rtos_task_name(task));
    ASSERT(heap_get_usage() - usage >= sizeof(StaticTask_t));

    usage = heap_get_usage();
    ASSERT_EQ(0, RTOS_TASK_SCHEDULE("fast", 2, &task, &sc_stack, rtos_test_idle_task, NULL));
    ASSERT_STR_EQ("sc fast", rtos_task_name(task));
    ASSERT_EQ(SYS_ALLOCATION_SC_PRIORITY_BASE + 2, rtos_task_priority(task));
    ASSERT(heap_get_usage() - usage >= sizeof(StaticTask_t));
    PASS();
}

/* Stage memory grows upwards without a gap, kernel memory downwards, and both count as in use */
TEST rtos_test_alloc_ends(
    void)
{
    uint32_t usage = heap_get_usage();
    uint8_t *stage[2];
    uint8_t *kernel[2];

    ASSERT_EQ(0, rtos_alloc_stage((void **) &stage[0], 1));
    ASSERT_EQ(0, rtos_alloc((void **) &kernel[0], 12));
    ASSERT_EQ(0, rtos_alloc_stage((void **) &stage[1], 8));
    ASSERT_EQ(0, rtos_alloc((void **) &kernel[1], 8));

    ASSERT_EQ(stage[0] + 8, stage[1]);
    ASSERT_EQ(kernel[0] - 8, kernel[1]);
    ASSERT(stage[1] < kernel[1]);
    ASSERT_EQ(0, (uintptr_t) stage[0] % 8);
    ASSERT_EQ(0, (uintptr_t) kernel[0] % 8);
    ASSERT_EQ(8 + 16 + 8 + 8, heap_get_usage() - usage);
    PASS();
}

/* A handle works as the object did, and the object with the items of a queue is not in the memory of the stage */
TEST rtos_test_handle(
    void)
{
    const uint8_t *end = heap_get_stage_end();
    rtos_mutex_t mutex = {0};
    rtos_recursive_mutex_t recursive = {0};
    rtos_queue_t queue = {0};
    uint32_t item;

    ASSERT_EQ(0, rtos_mutex_init(&mutex));
    ASSERT_EQ(0, rtos_recursive_mutex_init(&recursive));
    ASSERT_EQ(0, rtos_queue_init(&queue, 2, sizeof(item)));
    ASSERT_EQ(end, heap_get_stage_end());

    ASSERT(rtos_mutex_take(&mutex, 0));
    ASSERT_FALSE(rtos_mutex_take(&mutex, 0));
    rtos_mutex_give(&mutex);
    ASSERT(rtos_mutex_take(&mutex, 0));
    rtos_mutex_give(&mutex);

    ASSERT(rtos_recursive_mutex_take(&recursive, 0));
    ASSERT(rtos_recursive_mutex_take(&recursive, 0));
    rtos_recursive_mutex_give(&recursive);
    rtos_recursive_mutex_give(&recursive);

    ASSERT(rtos_queue_send(&queue, &(uint32_t) {0x12345678}, 0));
    ASSERT(rtos_queue_send(&queue, &(uint32_t) {0x9abcdef0}, 0));
    ASSERT_FALSE(rtos_queue_send(&queue, &(uint32_t) {0}, 0));
    ASSERT(rtos_queue_receive(&queue, &item, 0));
    ASSERT_EQ_FMT(0x12345678u, item, "0x%x");
    ASSERT(rtos_queue_receive(&queue, &item, 0));
    ASSERT_EQ_FMT(0x9abcdef0u, item, "0x%x");
    ASSERT_FALSE(rtos_queue_receive(&queue, &item, 0));
    PASS();
}

/* An object belongs to the stage that loads; a task belongs to the stage of its stack, before it runs */
TEST rtos_test_handle_stage(
    void)
{
    typedef RTOS_TASK_STACK_MODULE(CRSF) module_stack_t;
    typedef RTOS_TASK_STACK(SYS_ALLOCATION_SC_STACK_WORDS) sc_stack_t;
    static uint16_t seen;
    module_stack_t *stack;
    rtos_task_t *task[2];
    rtos_task_t *module;
    rtos_mutex_t mutex[2] = {0};
    uint16_t stage[2];

    for (int i = 0; i < 2; i++) {
        ASSERT_EQ(0, stage_begin());
        stage[i] = stage_get_count();
        ASSERT_EQ(0, rtos_mutex_init(&mutex[i]));
        ASSERT_EQ(
            0,
            RTOS_TASK_SCHEDULE(
                "stage", i, &task[i], (sc_stack_t *) test_alloc(sizeof(sc_stack_t)), rtos_test_idle_task, NULL));
    }
    stack = test_alloc(sizeof(*stack));
    ASSERT_EQ(0, RTOS_TASK_MODULE(CRSF, "rx", &module, stack, rtos_test_stage_task, &seen));
    ASSERT_EQ(stage[1], rtos_task_stage(module));
    ASSERT_EQ(stage[1], seen);

    /* The task of a privileged module */
    ASSERT_EQ(0, rtos_alloc((void **) &stack, sizeof(*stack)));
    ASSERT_EQ(0, RTOS_TASK_MODULE(CRSF, "rx", &module, stack, rtos_test_stage_task, &seen));
    ASSERT_EQ(0, rtos_task_stage(module));
    ASSERT_EQ(0, seen);

    ASSERT_EQ(stage[0], rtos_task_stage(task[0]));
    ASSERT_EQ(stage[1], rtos_task_stage(task[1]));
    ASSERT_EQ(0, rtos_task_stage(rtos_task_current()));

    for (int i = 0; i < 2; i++) {
        ASSERT(kernel_object_is_valid(mutex[i].index, KERNEL_OBJECT_MUTEX, stage[i]));
        ASSERT_FALSE(kernel_object_is_valid(mutex[i].index, KERNEL_OBJECT_MUTEX, stage[1 - i]));
        ASSERT(kernel_object_is_valid(mutex[i].index, KERNEL_OBJECT_MUTEX, 0));
    }
    PASS();
}

TEST rtos_test_handle_invalid(
    void)
{
    rtos_mutex_t mutex = {0};

    ASSERT_FALSE(kernel_object_is_valid(mutex.index, KERNEL_OBJECT_MUTEX, 0));
    ASSERT_FALSE(kernel_object_is_valid(mutex.index, KERNEL_OBJECT_NONE, 0));
    ASSERT_EQ(0, rtos_mutex_init(&mutex));
    ASSERT(kernel_object_is_valid(mutex.index, KERNEL_OBJECT_MUTEX, 0));
    ASSERT_FALSE(kernel_object_is_valid(mutex.index, KERNEL_OBJECT_RECURSIVE_MUTEX, 0));
    ASSERT_FALSE(kernel_object_is_valid(mutex.index, KERNEL_OBJECT_QUEUE, 0));
    ASSERT_FALSE(kernel_object_is_valid(mutex.index + 1, KERNEL_OBJECT_MUTEX, 0));
    ASSERT_FALSE(kernel_object_is_valid(UINT16_MAX, KERNEL_OBJECT_MUTEX, 0));
    PASS();
}

/* The use of a handle without an init ends the program */
TEST rtos_test_handle_halts(
    void)
{
    static const rtos_mutex_t mutex;
    int status;
    pid_t done;
    pid_t pid = fork();

    ASSERT(pid >= 0);
    if (pid == 0) {
        close(STDERR_FILENO);
        rtos_mutex_take(&mutex, 0);
        _exit(EXIT_SUCCESS);
    }
    /* The tick interrupts the wait */
    do {
        done = waitpid(pid, &status, 0);
    } while (done < 0 && errno == EINTR);
    ASSERT_EQ(pid, done);
    ASSERT(WIFSIGNALED(status));
    ASSERT_EQ(SIGABRT, WTERMSIG(status));
    PASS();
}

/* The indexes go on over the blocks of the table, up to its end; a full table is an error of the load */
TEST rtos_test_handle_table_full(
    void)
{
    rtos_mutex_t mutex = {0};
    uint16_t last = 0;
    uint32_t usage;

    rtos_set_out_of_memory(rtos_test_out_of_memory);
    rtos_test_missing = 0;
    ASSERT_EQ(0, rtos_mutex_init(&mutex));
    while (mutex.index < KERNEL_OBJECT_MAX) {
        last = mutex.index;
        ASSERT_EQ(0, rtos_mutex_init(&mutex));
        ASSERT_EQ(last + 1, mutex.index);
        ASSERT(rtos_mutex_take(&mutex, 0));
    }
    ASSERT_EQ(0, rtos_test_missing);

    usage = heap_get_usage();
    ASSERT_EQ(-1, rtos_mutex_init(&mutex));
    ASSERT_EQ(KERNEL_OBJECT_MAX, mutex.index);
    ASSERT_EQ(RTOS_LIMIT_OBJECTS, rtos_test_limit);
    ASSERT_EQ(KERNEL_OBJECT_MAX, rtos_test_missing);
    ASSERT_EQ(usage, heap_get_usage());
    PASS();
}

/* The last tests: they take the rest of the heap */

/* A block that is too large leaves the heap as it is, also with a size whose rounding wraps */
TEST rtos_test_alloc_does_not_fit(
    void)
{
    uint32_t usage = heap_get_usage();
    uint32_t left = heap_get_size() - usage;
    void *block = NULL;

    rtos_set_out_of_memory(rtos_test_out_of_memory);
    ASSERT_EQ(-1, rtos_alloc_stage(&block, left + 1));
    ASSERT_EQ(RTOS_LIMIT_MEMORY, rtos_test_limit);
    ASSERT_EQ(left + 1, rtos_test_missing);
    ASSERT_EQ(-1, rtos_alloc(&block, left + 1));
    ASSERT_EQ(-1, rtos_alloc_stage(&block, SIZE_MAX));
    ASSERT_EQ(-1, rtos_alloc(&block, SIZE_MAX));
    ASSERT_EQ(SIZE_MAX, rtos_test_missing);
    ASSERT_EQ(NULL, block);
    ASSERT_EQ(usage, heap_get_usage());
    PASS();
}

TEST rtos_test_task_does_not_fit(
    void)
{
    static RTOS_TASK_STACK_MODULE(CRSF) stack;
    static RTOS_TASK_STACK(SYS_ALLOCATION_SC_STACK_WORDS) sc_stack;
    rtos_task_t *task = NULL;

    ASSERT(heap_alloc_stage(heap_get_size() - heap_get_usage() - sizeof(StaticTask_t) / 2) != NULL);

    ASSERT_EQ(-1, RTOS_TASK_MODULE(CRSF, "rx", &task, &stack, rtos_test_idle_task, NULL));
    ASSERT_EQ(sizeof(StaticTask_t), rtos_test_missing);
    ASSERT_EQ(NULL, task);

    rtos_test_missing = 0;
    ASSERT_EQ(-1, RTOS_TASK_SCHEDULE("fast", 2, &task, &sc_stack, rtos_test_idle_task, NULL));
    ASSERT_EQ(sizeof(StaticTask_t), rtos_test_missing);
    ASSERT_EQ(NULL, task);
    PASS();
}

/* The two ends meet: the last bytes go to either of them, and then nothing fits */
TEST rtos_test_alloc_ends_meet(
    void)
{
    uint8_t *stage;
    uint8_t *kernel;
    void *block = NULL;

    ASSERT_EQ(0, rtos_alloc_stage((void **) &stage, heap_get_size() - heap_get_usage() - 16));
    ASSERT_EQ(0, rtos_alloc((void **) &kernel, 8));
    ASSERT_EQ(0, rtos_alloc_stage((void **) &stage, 8));
    ASSERT_EQ(stage + 8, kernel);
    ASSERT_EQ(heap_get_size(), heap_get_usage());

    ASSERT_EQ(-1, rtos_alloc_stage(&block, 1));
    ASSERT_EQ(-1, rtos_alloc(&block, 1));
    ASSERT_EQ(NULL, block);
    PASS();
}

SUITE(rtos_task)
{
    RUN_TEST(rtos_test_alloc_ends);
    RUN_TEST(rtos_test_task_control_block);
    RUN_TEST(rtos_test_alloc_does_not_fit);
    RUN_TEST(rtos_test_task_does_not_fit);
    RUN_TEST(rtos_test_alloc_ends_meet);
}

/* The last test fills the table */
SUITE(rtos_handle)
{
    RUN_TEST(rtos_test_handle);
    RUN_TEST(rtos_test_handle_stage);
    RUN_TEST(rtos_test_handle_invalid);
    RUN_TEST(rtos_test_handle_halts);
    RUN_TEST(rtos_test_handle_table_full);
}

SUITE(rtos_time)
{
    RUN_TEST(rtos_test_busy_wait);
}

SUITE(rtos_atomic)
{
    RUN_TEST(rtos_test_atomic_u32_basic);
    RUN_TEST(rtos_test_atomic_u32_wrap);
    RUN_TEST(rtos_test_atomic_u32_tasks);
#ifdef RTOS_ATOMIC_STDATOMIC
    RUN_TEST(rtos_test_atomic_u32_threads);
#endif
}

SUITE(rtos_notify)
{
    RUN_TEST(rtos_test_other_kind_does_not_end_wait);
    RUN_TEST(rtos_test_wait_leaves_other_kind);
    RUN_TEST(rtos_test_clear_leaves_other_kind);
}

GREATEST_MAIN_DEFS();

static void rtos_test_task(
    void *storage)
{
    RUN_SUITE(rtos_time);
    RUN_SUITE(rtos_notify);
    RUN_SUITE(rtos_atomic);
    RUN_SUITE(rtos_handle);
    RUN_SUITE(rtos_task);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, rtos_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
