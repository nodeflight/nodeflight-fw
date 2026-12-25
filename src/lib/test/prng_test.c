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
 * Checks lib/prng.c: the splitmix64 sequence of fixed seeds against a reference implementation, absorbing, and the
 * independence of two generators with the same seed.
 */

#include "lib/prng.h"

#include "greatest.h"

#include <stddef.h>

/* Outputs of a Python reference of splitmix64: state += 0x9e3779b97f4a7c15, finalizer, high 32 bits */
static const uint32_t prng_test_seed0[] = {
    0xe220a839,
    0x6e789e6a,
    0x06c45d18,
    0xf88bb8a8,
};
static const uint32_t prng_test_seed1[] = {
    0x157a3807,
    0xd573529b,
    0x2f90b72e,
    0xa2d41933,
};

static void prng_test_check(
    uint64_t seed,
    const uint32_t *expected,
    size_t count,
    int *failed)
{
    prng_t prng;

    prng_init(&prng, seed);
    for (size_t i = 0; i < count; i++) {
        if (prng_get(&prng) != expected[i]) {
            *failed = 1;
        }
    }
}

TEST prng_test_reference(
    void)
{
    int failed = 0;

    prng_test_check(0, prng_test_seed0, 4, &failed);
    ASSERT_EQ(0, failed);
    prng_test_check(UINT64_C(0x0123456789abcdef), prng_test_seed1, 4, &failed);
    ASSERT_EQ(0, failed);
    PASS();
}

TEST prng_test_independent(
    void)
{
    prng_t a;
    prng_t b;

    prng_init(&a, UINT64_C(0x0123456789abcdef));
    prng_init(&b, UINT64_C(0x0123456789abcdef));

    /* Stepping a leaves b at the start of the sequence */
    ASSERT_EQ_FMT(prng_test_seed1[0], prng_get(&a), "0x%08x");
    ASSERT_EQ_FMT(prng_test_seed1[1], prng_get(&a), "0x%08x");
    ASSERT_EQ_FMT(prng_test_seed1[0], prng_get(&b), "0x%08x");
    ASSERT_EQ_FMT(prng_test_seed1[2], prng_get(&a), "0x%08x");
    ASSERT_EQ_FMT(prng_test_seed1[1], prng_get(&b), "0x%08x");
    PASS();
}

TEST prng_test_absorb(
    void)
{
    prng_t absorbed;
    prng_t direct;

    /* Absorbing 1, 2, 3 into state 0 gives state 0xa55bdf37c08724b5 (splitmix64 finalizer, from a Python model) */
    prng_init(&absorbed, 0);
    for (uint32_t word = 1; word <= 3; word++) {
        prng_absorb(&absorbed, word);
    }
    prng_init(&direct, UINT64_C(0xa55bdf37c08724b5));
    for (int i = 0; i < 4; i++) {
        ASSERT_EQ_FMT(prng_get(&direct), prng_get(&absorbed), "0x%08x");
    }

    /* Entropy absorbed at run time changes the rest of the sequence */
    prng_absorb(&absorbed, 1);
    ASSERT(prng_get(&direct) != prng_get(&absorbed));
    PASS();
}

SUITE(prng_suite)
{
    RUN_TEST(prng_test_reference);
    RUN_TEST(prng_test_independent);
    RUN_TEST(prng_test_absorb);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(prng_suite);
    GREATEST_MAIN_END();
}
