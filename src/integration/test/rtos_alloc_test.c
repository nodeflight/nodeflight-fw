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
 * Checks that rtos_close_alloc() ends the allocation. A program of its own, as nothing opens it again.
 */

#include "integration/heap.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>

#define RTOS_ALLOC_TEST_SIZE 64

static rtos_limit_t rtos_alloc_test_limit;
static size_t rtos_alloc_test_count;

static void rtos_alloc_test_report(
    rtos_limit_t limit,
    size_t count)
{
    rtos_alloc_test_limit = limit;
    rtos_alloc_test_count = count;
}

static void rtos_alloc_test_idle_task(
    void *storage)
{
    rtos_task_suspend_self();
}

/**
 * The requests that succeed before fail after it, with free memory left, and the free memory stays the same
 *
 * @verifies nffwplt-mem-1@1
 */
TEST rtos_alloc_test_close(
    void)
{
    static RTOS_TASK_STACK_MODULE(CRSF) stack[2];
    rtos_task_t *task = NULL;
    rtos_mutex_t mutex[2];
    void *block = NULL;
    uint32_t usage;

    rtos_set_out_of_memory(rtos_alloc_test_report);
    ASSERT_EQ(0, rtos_alloc(&block, RTOS_ALLOC_TEST_SIZE));
    ASSERT_EQ(0, rtos_alloc_fast(&block, RTOS_ALLOC_TEST_SIZE));
    ASSERT_EQ(0, rtos_alloc_stage(&block, RTOS_ALLOC_TEST_SIZE));
    ASSERT_EQ(0, RTOS_TASK_MODULE(CRSF, "a", &task, &stack[0], rtos_alloc_test_idle_task, NULL));
    ASSERT_EQ(0, rtos_mutex_init(&mutex[0]));

    rtos_close_alloc();
    usage = heap_get_usage();
    ASSERT(heap_get_size() - usage > sizeof(StaticTask_t));
    block = NULL;
    task = NULL;

    ASSERT_EQ(-1, rtos_alloc(&block, RTOS_ALLOC_TEST_SIZE));
    ASSERT_EQ(RTOS_LIMIT_LOAD, rtos_alloc_test_limit);
    ASSERT_EQ(RTOS_ALLOC_TEST_SIZE, rtos_alloc_test_count);
    rtos_alloc_test_limit = RTOS_LIMIT_MEMORY;
    ASSERT_EQ(-1, rtos_alloc_fast(&block, RTOS_ALLOC_TEST_SIZE));
    ASSERT_EQ(RTOS_LIMIT_LOAD, rtos_alloc_test_limit);
    rtos_alloc_test_limit = RTOS_LIMIT_MEMORY;
    ASSERT_EQ(-1, rtos_alloc_stage(&block, RTOS_ALLOC_TEST_SIZE));
    ASSERT_EQ(RTOS_LIMIT_LOAD, rtos_alloc_test_limit);
    ASSERT_EQ(NULL, block);
    ASSERT_EQ(-1, RTOS_TASK_MODULE(CRSF, "b", &task, &stack[1], rtos_alloc_test_idle_task, NULL));
    ASSERT_EQ(NULL, task);
    ASSERT_EQ(-1, rtos_mutex_init(&mutex[1]));
    ASSERT_EQ(usage, heap_get_usage());
    PASS();
}

SUITE(rtos_alloc_suite)
{
    RUN_TEST(rtos_alloc_test_close);
}

GREATEST_MAIN_DEFS();

static void rtos_alloc_test_task(
    void *storage)
{
    RUN_SUITE(rtos_alloc_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, rtos_alloc_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
