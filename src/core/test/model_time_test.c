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

#include "core/model_time.h"

#include "lib/prng.h"
#include "model_time_sim.h"
#include "integration/rtos.h"

#include "systime.h"

#include "greatest.h"

#include <inttypes.h>
#include <stdint.h>

static model_time_t model_time_test_us(
    uint64_t us)
{
    return (model_time_t) {.us = us};
}

static enum greatest_test_res model_time_test_check_ms(
    uint64_t us)
{
    ASSERT_EQ_FMT(us / 1000, model_time_get_ms(model_time_test_us(us)), "%" PRIu64);
    PASS();
}

/* Against a division of 64 bits: around each power of two, around 2^32 ms, and at random */
TEST model_time_test_ms(
    void)
{
    prng_t prng;
    int bit;
    int i;

    for (bit = 0; bit < 64; bit++) {
        for (i = -2000; i <= 2000; i++) {
            CHECK_CALL(model_time_test_check_ms((UINT64_C(1) << bit) + i));
        }
    }
    for (i = -2000; i <= 2000; i++) {
        CHECK_CALL(model_time_test_check_ms((UINT64_C(1000) << 32) + i));
    }
    prng_init(&prng, 1);
    for (i = 0; i < 1000000; i++) {
        uint64_t us = (uint64_t) prng_get(&prng) << 32 | prng_get(&prng);

        CHECK_CALL(model_time_test_check_ms(us >> (i % 64)));
    }
    PASS();
}

/* Across 2^32 us, where a time of 32 bits wraps */
TEST model_time_test_elapsed(
    void)
{
    model_time_t last = model_time_test_us(UINT64_C(0xffffff00));

    ASSERT_EQ(0x200, model_time_elapsed_us(model_time_test_us(UINT64_C(0x100000100)), last));
    ASSERT_EQ(UINT64_C(0x500000000), model_time_elapsed_us(model_time_test_us(UINT64_C(0x5ffffff00)), last));
    ASSERT_EQ(0.0f, model_time_elapsed_sec(last, last));
    ASSERT_IN_RANGE(1.0f, model_time_elapsed_sec(model_time_test_us(1000000), model_time_test_us(0)), 1e-6f);
    ASSERT_IN_RANGE(0.25f, model_time_elapsed_sec(model_time_test_us(1250000), model_time_test_us(1000000)), 1e-6f);
    ASSERT_IN_RANGE(512e-6f, model_time_elapsed_sec(model_time_test_us(UINT64_C(0x100000100)), last), 1e-10f);
    PASS();
}

/* The time of the host, until a simulation sets it */
TEST model_time_test_simulated(
    void)
{
    uint64_t before = systime_get_us();
    model_time_t now = model_time_now();

    ASSERT(before <= now.us && now.us <= systime_get_us());
    model_time_simulate();
    ASSERT_EQ(0, model_time_now().us);
    model_time_set(model_time_test_us(UINT64_C(0x123456789a)));
    /* The time of the RTOS goes on, so the wait ends, and the model time does not follow it */
    rtos_busy_wait_us(1000);
    ASSERT_EQ(UINT64_C(0x123456789a), model_time_now().us);
    PASS();
}

SUITE(model_time)
{
    RUN_TEST(model_time_test_ms);
    RUN_TEST(model_time_test_elapsed);
    RUN_TEST(model_time_test_simulated);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    systime_init();
    RUN_SUITE(model_time);
    GREATEST_MAIN_END();
}
