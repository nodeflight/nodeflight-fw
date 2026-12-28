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
 * Checks lib/arming.c: the life of a permit, and that wrong data is never a permit. A second implementation of the
 * scrambling gives the time that any word stands for, which shows for a pair of words whether a ms exists at which it
 * is valid.
 */

#include "lib/arming.h"
#include "lib/prng.h"

#include "greatest.h"

#include <stddef.h>

#define ARMING_TEST_LIFETIME      200
#define ARMING_TEST_COUNT(_array) (sizeof(_array) / sizeof((_array)[0]))

/* Times of issue: in milliseconds: around 0 and the wrap, and some between */
static const uint32_t arming_test_times[] = {0, 1, 199, 200, 12345678, 0x7fffffff, 0x80000000, 0xffffff38, 0xffffffff};

/* What memory holds: null, all ones, numbers, the fill patterns of FreeRTOS and of debuggers, a NaN and addresses */
static const uint32_t arming_test_patterns[] = {
    0x00000000, 0xffffffff, 0x00000001, 0x3f800000, 0xbf800000, 0x7fc00000, 0x7fffffff,
    0x80000000, 0xa5a5a5a5, 0xdeadbeef, 0xcccccccc, 0xcdcdcdcd, 0x55555555, 0xaaaaaaaa,
    0xfefefefe, 0x01010101, 0x20000000, 0x08000000, 0x10000000, 0x40000000, 0xe000e000,
};

static model_time_t arming_test_ms(
    uint32_t ms)
{
    return (model_time_t) {.us = (uint64_t) ms * 1000};
}

static arming_permit_t arming_test_permit(
    uint32_t word_0,
    uint32_t word_1)
{
    arming_permit_t permit;

    rtos_atomic_u32_store(&permit.words[0], word_0);
    rtos_atomic_u32_store(&permit.words[1], word_1);
    return permit;
}

static uint32_t arming_test_word(
    int index,
    uint32_t ms)
{
    arming_permit_t permit;

    arming_issue_at(&permit, arming_test_ms(ms));
    return rtos_atomic_u32_load(&permit.words[index]);
}

/* Inverts x ^ (x >> shift) bit by bit, from the top */
static uint32_t arming_test_unshift(
    uint32_t value,
    int shift)
{
    uint32_t x = 0;
    int i;

    for (i = 31; i >= 0; i--) {
        uint32_t above = (i + shift > 31) ? 0 : (x >> (i + shift)) & 1;
        x |= (((value >> i) & 1) ^ above) << i;
    }
    return x;
}

/* Divides by an odd factor modulo 2^32, bit by bit */
static uint32_t arming_test_divide(
    uint32_t value,
    uint32_t factor)
{
    uint32_t x = 0;
    int i;

    for (i = 0; i < 32; i++) {
        if (((value - x * factor) >> i) & 1) {
            x |= UINT32_C(1) << i;
        }
    }
    return x;
}

/* The time of issue that a word stands for */
static uint32_t arming_test_time(
    int index,
    uint32_t word)
{
    static const uint32_t constants[2][3] = {
        {0x5ba9d417, 0x85ebca6b, 0xc2b2ae35},
        {0xc2a75e39, 0x21f0aaad, 0x735a2d97},
    };
    uint32_t x = arming_test_divide(arming_test_unshift(word, 16), constants[index][2]);

    x = arming_test_divide(arming_test_unshift(x, 15), constants[index][1]);
    return arming_test_unshift(x, 16) ^ constants[index][0];
}

/* A time at which both words are valid exists only if their times are less than the lifetime apart */
static bool arming_test_is_ever_valid(
    uint32_t word_0,
    uint32_t word_1)
{
    uint32_t difference = arming_test_time(0, word_0) - arming_test_time(1, word_1);

    return difference < ARMING_TEST_LIFETIME || -difference < ARMING_TEST_LIFETIME;
}

/* Valid from the issue on for 200 ms, across the wrap of the milliseconds, and not before the issue */
TEST arming_test_life(
    void)
{
    size_t i;

    for (i = 0; i < ARMING_TEST_COUNT(arming_test_times); i++) {
        uint32_t ms = arming_test_times[i];
        arming_permit_t permit;
        uint32_t age;

        arming_issue_at(&permit, arming_test_ms(ms));
        for (age = 0; age < 1000; age++) {
            ASSERT_EQ(age < ARMING_TEST_LIFETIME, arming_is_valid_at(&permit, arming_test_ms(ms + age)));
        }
        for (age = 1; age < 1000; age++) {
            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms - age)));
        }
        ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms + 0x80000000)));

        arming_revoke(&permit);
        ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms)));
    }
    PASS();
}

/* A producer that is interrupted between the words */
TEST arming_test_torn(
    void)
{
    uint32_t old_0 = arming_test_word(0, 1000);
    uint32_t old_1 = arming_test_word(1, 1000);
    uint32_t new_0 = arming_test_word(0, 1199);
    arming_permit_t permit = arming_test_permit(new_0, old_1);

    /* Refreshed: valid until the older word expires */
    ASSERT(arming_is_valid_at(&permit, arming_test_ms(1199)));
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1200)));
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1198)));
    /* Revoked: one word is enough, whichever */
    permit = arming_test_permit(0, old_1);
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1000)));
    permit = arming_test_permit(old_0, 0);
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1000)));
    PASS();
}

/* The implementation of this test gives the time of issue for words of arming_issue_at() */
TEST arming_test_reference(
    void)
{
    prng_t prng;
    int i;

    prng_init(&prng, 1);
    for (i = 0; i < 100000; i++) {
        uint32_t ms = (i < (int) ARMING_TEST_COUNT(arming_test_times)) ? arming_test_times[i] : prng_get(&prng);
        ASSERT_EQ_FMT(ms, arming_test_time(0, arming_test_word(0, ms)), "%08x");
        ASSERT_EQ_FMT(ms, arming_test_time(1, arming_test_word(1, ms)), "%08x");
    }
    PASS();
}

/* No pair of patterns is valid at any time */
TEST arming_test_never_valid(
    void)
{
    size_t i;
    size_t k;

    for (i = 0; i < ARMING_TEST_COUNT(arming_test_patterns); i++) {
        for (k = 0; k < ARMING_TEST_COUNT(arming_test_patterns); k++) {
            ASSERT_FALSE(arming_test_is_ever_valid(arming_test_patterns[i], arming_test_patterns[k]));
        }
    }
    /* Also not a word of a permit beside itself, or the two words swapped */
    for (i = 0; i < ARMING_TEST_COUNT(arming_test_times); i++) {
        uint32_t word_0 = arming_test_word(0, arming_test_times[i]);
        uint32_t word_1 = arming_test_word(1, arming_test_times[i]);

        ASSERT(arming_test_is_ever_valid(word_0, word_1));
        ASSERT_FALSE(arming_test_is_ever_valid(word_0, word_0));
        ASSERT_FALSE(arming_test_is_ever_valid(word_1, word_1));
        ASSERT_FALSE(arming_test_is_ever_valid(word_1, word_0));
    }
    PASS();
}

/* One bit of a valid permit changes: refused at once. Of an expired permit, in one or in both words: not valid */
TEST arming_test_bits(
    void)
{
    prng_t prng;
    int trial;

    prng_init(&prng, 2);
    for (trial = 0; trial < 1000; trial++) {
        uint32_t ms = prng_get(&prng);
        uint32_t expired = ms + ARMING_TEST_LIFETIME + prng_get(&prng) % 100000;
        uint32_t word_0 = arming_test_word(0, ms);
        uint32_t word_1 = arming_test_word(1, ms);
        int i;
        int k;

        for (i = 0; i < 32; i++) {
            uint32_t flip_0 = word_0 ^ (UINT32_C(1) << i);
            arming_permit_t permit = arming_test_permit(flip_0, word_1);

            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms)));
            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(expired)));
            permit = arming_test_permit(word_0, word_1 ^ (UINT32_C(1) << i));
            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms)));
            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(expired)));
            for (k = 0; k < 32; k++) {
                permit = arming_test_permit(flip_0, word_1 ^ (UINT32_C(1) << k));
                ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(expired)));
            }
        }
    }
    PASS();
}

/* Random words at random times: each check has the chance 2.2e-15 */
TEST arming_test_random(
    void)
{
    prng_t prng;
    int i;

    prng_init(&prng, 3);
    for (i = 0; i < 10000000; i++) {
        uint32_t word_0 = prng_get(&prng);
        arming_permit_t permit = arming_test_permit(word_0, prng_get(&prng));

        ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(prng_get(&prng))));
    }
    PASS();
}

/* The versions that read the model time */
TEST arming_test_now(
    void)
{
    static arming_permit_t permit;

    ASSERT_FALSE(arming_is_valid(&permit));
    arming_issue(&permit);
    ASSERT(arming_is_valid(&permit));
    arming_revoke(&permit);
    ASSERT_FALSE(arming_is_valid(&permit));
    PASS();
}

SUITE(arming_suite)
{
    RUN_TEST(arming_test_life);
    RUN_TEST(arming_test_torn);
    RUN_TEST(arming_test_reference);
    RUN_TEST(arming_test_never_valid);
    RUN_TEST(arming_test_bits);
    RUN_TEST(arming_test_random);
    RUN_TEST(arming_test_now);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(arming_suite);
    GREATEST_MAIN_END();
}
