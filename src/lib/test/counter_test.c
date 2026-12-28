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

#include "lib/counter.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdint.h>

/* The state of a counter and its interrupt at a time */
typedef struct {
    uint64_t time;
    /* The time from which the interrupt runs at once again; until then it waits */
    uint64_t masked_until;
    unsigned int bits;
} counter_test_t;

/* Overflows that the interrupt has counted: none of those since it waits, from half a period before masked_until */
static uint32_t counter_test_overflows(
    const counter_test_t *test,
    uint64_t masked_from)
{
    uint64_t counted = (test->time < test->masked_until) ? masked_from : test->time;

    return (uint32_t) (counted >> test->bits);
}

/**
 * Reads the counter as systime_get_us() does, with the time going on by step between the three reads
 */
static uint64_t counter_test_read(
    counter_test_t *test,
    uint64_t masked_from,
    uint32_t step)
{
    uint32_t overflows;
    uint32_t low;
    bool pending;

    do {
        overflows = counter_test_overflows(test, masked_from);
        test->time += step;
        low = (uint32_t) (test->time & ((UINT64_C(1) << test->bits) - 1));
        test->time += step;
        pending = (uint32_t) (test->time >> test->bits) != counter_test_overflows(test, masked_from);
        test->time += step;
    } while (counter_test_overflows(test, masked_from) != overflows);
    return counter_extend(overflows, low, pending, test->bits);
}

/* Each time around two overflows, with the interrupt masked from each time before, and each order of the reads */
TEST counter_test_pending(
    unsigned int bits)
{
    uint64_t period = UINT64_C(1) << bits;
    int from;
    int at;
    uint32_t step;

    for (from = -6; from <= 6; from++) {
        for (at = from; at <= 12; at++) {
            for (step = 0; step <= 3; step++) {
                uint64_t masked_from = 7 * period + from;
                uint64_t before = 7 * period + at;
                counter_test_t test = {.time = before, .masked_until = masked_from + period / 2, .bits = bits};
                uint64_t read = counter_test_read(&test, masked_from, step);

                ASSERT(read >= before);
                ASSERT(read <= test.time);
                /* The mask ends between the reads */
                test = (counter_test_t) {.time = before, .masked_until = before + 2, .bits = bits};
                read = counter_test_read(&test, masked_from, step);
                ASSERT(read >= before);
                ASSERT(read <= test.time);
            }
        }
    }
    PASS();
}

/* The latest overflow that still counts, and one before the read of a counter in its upper half */
TEST counter_test_half(
    void)
{
    ASSERT_EQ(UINT64_C(0x00037fff), counter_extend(2, 0x7fff, true, 16));
    ASSERT_EQ(UINT64_C(0x00028000), counter_extend(2, 0x8000, true, 16));
    ASSERT_EQ(UINT64_C(0x0002ffff), counter_extend(2, 0xffff, true, 16));
    ASSERT_EQ(UINT64_C(0x00020000), counter_extend(2, 0, false, 16));
    ASSERT_EQ(UINT64_C(0x37fffffff), counter_extend(2, 0x7fffffff, true, 32));
    ASSERT_EQ(UINT64_C(0x280000000), counter_extend(2, 0x80000000, true, 32));
    ASSERT_EQ(UINT64_C(0x2ffffffff), counter_extend(2, 0xffffffff, false, 32));
    PASS();
}

SUITE(counter)
{
    greatest_set_test_suffix("16");
    RUN_TEST1(counter_test_pending, 16);
    greatest_set_test_suffix("32");
    RUN_TEST1(counter_test_pending, 32);
    RUN_TEST(counter_test_half);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(counter);
    GREATEST_MAIN_END();
}
