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
 * Checks the pool of heap_alloc_fast(), which the host does not have: the test gives it one
 */

#include "integration/heap.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>

static uint8_t heap_fast_test_memory[64] __attribute__((aligned(16)));

static bool heap_fast_test_is_in_pool(
    const uint8_t *block)
{
    return block >= heap_fast_test_memory && block < heap_fast_test_memory + sizeof(heap_fast_test_memory);
}

/* A block that does not fit goes to the end of the heap, and a later one that fits still to the pool */
TEST heap_fast_test_pool(
    void)
{
    const uint32_t usage = heap_get_usage();
    uint8_t *block[4];

    block[0] = heap_alloc_fast(33);
    ASSERT_EQ(heap_fast_test_memory, block[0]);
    ASSERT_EQ(usage, heap_get_usage());

    block[1] = heap_alloc_fast(25);
    ASSERT_FALSE(heap_fast_test_is_in_pool(block[1]));
    ASSERT_EQ(usage + 32, heap_get_usage());

    block[2] = heap_alloc_fast(24);
    ASSERT_EQ(heap_fast_test_memory + 40, block[2]);
    ASSERT_EQ(usage + 32, heap_get_usage());

    /* Full, to the last byte */
    block[3] = heap_alloc_fast(1);
    ASSERT_FALSE(heap_fast_test_is_in_pool(block[3]));
    ASSERT_EQ(usage + 40, heap_get_usage());
    PASS();
}

/* No wrap of the size, in the pool or in the heap */
TEST heap_fast_test_does_not_fit(
    void)
{
    const uint32_t usage = heap_get_usage();

    ASSERT_EQ(NULL, heap_alloc_fast(SIZE_MAX));
    ASSERT_EQ(NULL, heap_alloc_fast(heap_get_size() - usage + 1));
    ASSERT_EQ(usage, heap_get_usage());
    PASS();
}

/* The other allocations leave the pool alone */
TEST heap_fast_test_others(
    void)
{
    heap_init();
    heap_set_fast(heap_fast_test_memory, sizeof(heap_fast_test_memory));
    ASSERT_FALSE(heap_fast_test_is_in_pool(heap_alloc(8)));
    ASSERT_FALSE(heap_fast_test_is_in_pool(heap_alloc_stage(8)));
    ASSERT_EQ(heap_fast_test_memory, heap_alloc_fast(sizeof(heap_fast_test_memory)));
    PASS();
}

/* A target without a pool */
TEST heap_fast_test_none(
    void)
{
    heap_init();
    ASSERT_FALSE(heap_fast_test_is_in_pool(heap_alloc_fast(8)));
    ASSERT_EQ(8, heap_get_usage());
    PASS();
}

SUITE(heap_fast_suite)
{
    RUN_TEST(heap_fast_test_pool);
    RUN_TEST(heap_fast_test_does_not_fit);
    RUN_TEST(heap_fast_test_others);
    RUN_TEST(heap_fast_test_none);
}

GREATEST_MAIN_DEFS();

static void heap_fast_test_task(
    void *storage)
{
    RUN_SUITE(heap_fast_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    heap_set_fast(heap_fast_test_memory, sizeof(heap_fast_test_memory));
    RTOS_TASK_SYSTEM(MAIN, NULL, heap_fast_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
