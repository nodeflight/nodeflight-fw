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
 * scrambling gives the time that any word stands for, which shows for a pair of words whether a time exists at which it
 * is valid, in all 2^42 ms before the words repeat.
 *
 * @program-verifies nffwlib-age-1@1
 */

#include "lib/arming.h"
#include "lib/prng.h"

#include "greatest.h"

#include <stddef.h>

#define ARMING_TEST_LIFETIME      200
#define ARMING_TEST_COUNT(_array) (sizeof(_array) / sizeof((_array)[0]))

/* The first word repeats after this time, in milliseconds */
#define ARMING_TEST_WRAP (UINT64_C(1) << 32)
/* Both words repeat after this time, 139 years */
#define ARMING_TEST_REPEAT (UINT64_C(1) << 42)

/* Times of issue in milliseconds: around 0, the wraps of both words and the edges of a block, and some between */
static const uint64_t arming_test_times[] = {
    0,
    1,
    199,
    200,
    1023,
    1024,
    12345678,
    0x7fffffff,
    0x80000000,
    0xffffff38,
    0xffffffff,
    0x100000000,
    0x123456789ab,
    0x3ffffffff38,
    0x3ffffffffff,
};

/* What memory holds: null, all ones, numbers, the fill patterns of FreeRTOS and of debuggers, a NaN and addresses */
static const uint32_t arming_test_patterns[] = {
    0x00000000, 0xffffffff, 0x00000001, 0x3f800000, 0xbf800000, 0x7fc00000, 0x7fffffff,
    0x80000000, 0xa5a5a5a5, 0xdeadbeef, 0xcccccccc, 0xcdcdcdcd, 0x55555555, 0xaaaaaaaa,
    0xfefefefe, 0x01010101, 0x20000000, 0x08000000, 0x10000000, 0x40000000, 0xe000e000,
};

static model_time_t arming_test_ms(
    uint64_t ms)
{
    return (model_time_t) {.us = ms * 1000};
}

static uint64_t arming_test_random_ms(
    prng_t *prng)
{
    uint64_t high = prng_get(prng);

    return (high << 32 | prng_get(prng)) % ARMING_TEST_REPEAT;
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
    uint64_t ms)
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

/* The time of issue that a word stands for: milliseconds in the first one, blocks of 1024 ms in the second one */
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

/* The first word is young for the lifetime in each 2^32 ms. In one of these times the second one is as well if the bits
 * that both have are of the same block or of the one before */
static bool arming_test_is_ever_valid(
    uint32_t word_0,
    uint32_t word_1)
{
    uint32_t first_ms = arming_test_time(0, word_0);
    uint32_t last_ms = first_ms + ARMING_TEST_LIFETIME - 1;
    uint32_t block = arming_test_time(1, word_1);

    return (((first_ms >> 10) - block) & 0x3fffff) <= 1 || (((last_ms >> 10) - block) & 0x3fffff) <= 1;
}

/**
 * Valid from the issue on for 200 ms, across the wraps of the words, and not before the issue
 *
 * @verifies nffwlib-age-4@2
 */
TEST arming_test_life(
    void)
{
    size_t i;

    for (i = 0; i < ARMING_TEST_COUNT(arming_test_times); i++) {
        uint64_t ms = arming_test_times[i];
        arming_permit_t permit;
        uint64_t age;

        arming_issue_at(&permit, arming_test_ms(ms));
        for (age = 0; age < 1000; age++) {
            ASSERT_EQ(age < ARMING_TEST_LIFETIME, arming_is_valid_at(&permit, arming_test_ms(ms + age)));
        }
        for (age = 1; age < 1000 && age <= ms; age++) {
            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms - age)));
        }
        ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms + 0x80000000)));

        arming_revoke(&permit);
        ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms)));
    }
    PASS();
}

/**
 * An expired permit stays expired until both words repeat: at each wrap of the first one, only the second one tells
 *
 * @verifies nffwlib-age-4@2
 */
TEST arming_test_wrap(
    void)
{
    size_t i;

    for (i = 0; i < ARMING_TEST_COUNT(arming_test_times); i++) {
        uint64_t ms = arming_test_times[i];
        arming_permit_t permit;
        uint64_t age;

        arming_issue_at(&permit, arming_test_ms(ms));
        for (age = ARMING_TEST_WRAP; age < ARMING_TEST_REPEAT; age += ARMING_TEST_WRAP) {
            uint64_t k;

            for (k = 0; k < 2 * ARMING_TEST_LIFETIME; k++) {
                ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms + age + k)));
            }
            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms + age - 1)));
        }
        /* The limit of the format */
        ASSERT(arming_is_valid_at(&permit, arming_test_ms(ms + ARMING_TEST_REPEAT)));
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

    /* Refreshed: the first word counts. The producer ran at its time */
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1198)));
    ASSERT(arming_is_valid_at(&permit, arming_test_ms(1199)));
    ASSERT(arming_is_valid_at(&permit, arming_test_ms(1398)));
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1399)));
    /* After a stop of the producer: valid with a second word of the block before, not with an older one */
    permit = arming_test_permit(arming_test_word(0, 2047), old_1);
    ASSERT(arming_is_valid_at(&permit, arming_test_ms(2047)));
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(2048)));
    permit = arming_test_permit(arming_test_word(0, 2048), old_1);
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(2048)));
    /* Revoked: one word is enough, whichever */
    permit = arming_test_permit(0, old_1);
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1000)));
    permit = arming_test_permit(old_0, 0);
    ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(1000)));
    PASS();
}

/**
 * A reader between the two words of a renewal, or a renewal between the two of a reader: the state before or after it,
 * for each time from the issue before up to 3 s, and up to twice the life after the renewal
 *
 * @verifies nffwlib-data-3@1
 */
TEST arming_test_mixed(
    void)
{
    const uint64_t old_ms = 5000;
    uint64_t new_ms;
    uint64_t ms;

    for (new_ms = old_ms; new_ms <= old_ms + 3000; new_ms++) {
        arming_permit_t before = arming_test_permit(arming_test_word(0, old_ms), arming_test_word(1, old_ms));
        arming_permit_t after = arming_test_permit(arming_test_word(0, new_ms), arming_test_word(1, new_ms));
        arming_permit_t half = arming_test_permit(arming_test_word(0, new_ms), arming_test_word(1, old_ms));
        arming_permit_t other_half = arming_test_permit(arming_test_word(0, old_ms), arming_test_word(1, new_ms));

        for (ms = new_ms; ms < new_ms + 2 * ARMING_TEST_LIFETIME; ms++) {
            bool was = arming_is_valid_at(&before, arming_test_ms(ms));
            bool is = arming_is_valid_at(&after, arming_test_ms(ms));

            ASSERT(
                arming_is_valid_at(&half, arming_test_ms(ms)) == was ||
                arming_is_valid_at(&half, arming_test_ms(ms)) == is);
            ASSERT(
                arming_is_valid_at(&other_half, arming_test_ms(ms)) == was ||
                arming_is_valid_at(&other_half, arming_test_ms(ms)) == is);
        }
    }
    PASS();
}

/**
 * A revoked permit is not valid at the time of its end and after it, until the next issue
 *
 * @verifies nffwlib-age-2@1
 */
TEST arming_test_revoke(
    void)
{
    size_t i;

    for (i = 0; i < ARMING_TEST_COUNT(arming_test_times); i++) {
        uint64_t ms = arming_test_times[i];
        arming_permit_t permit;
        uint64_t k;

        arming_issue_at(&permit, arming_test_ms(ms));
        ASSERT(arming_is_valid_at(&permit, arming_test_ms(ms)));
        arming_revoke(&permit);
        for (k = 0; k < 2 * ARMING_TEST_LIFETIME; k++) {
            ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(ms + k)));
        }
        arming_issue_at(&permit, arming_test_ms(ms + 1));
        ASSERT(arming_is_valid_at(&permit, arming_test_ms(ms + 1)));
    }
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
        uint64_t ms = (i < (int) ARMING_TEST_COUNT(arming_test_times)) ? arming_test_times[i]
                                                                       : arming_test_random_ms(&prng);
        ASSERT_EQ_FMT((uint32_t) ms, arming_test_time(0, arming_test_word(0, ms)), "%08x");
        ASSERT_EQ_FMT((uint32_t) (ms / 1024), arming_test_time(1, arming_test_word(1, ms)), "%08x");
    }
    PASS();
}

/**
 * No pair of patterns is valid at any time
 *
 * @verifies nffwlib-data-1@1
 */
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
        uint64_t ms = arming_test_random_ms(&prng);
        uint64_t expired = ms + ARMING_TEST_LIFETIME + prng_get(&prng) % 100000;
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

/* Random words at random times: each check has the chance 2.2e-17 */
TEST arming_test_random(
    void)
{
    prng_t prng;
    int i;

    prng_init(&prng, 3);
    for (i = 0; i < 10000000; i++) {
        uint32_t word_0 = prng_get(&prng);
        arming_permit_t permit = arming_test_permit(word_0, prng_get(&prng));

        ASSERT_FALSE(arming_is_valid_at(&permit, arming_test_ms(arming_test_random_ms(&prng))));
    }
    PASS();
}

/**
 * One word replaced by a random one: the first word while it alone shows the expiry, the second one at the time of
 * issue. Valid with the chance 200 / 2^32 and 1 / 2^32 to 2 / 2^32. 2^28 trials give 12.5 and about 0.1 on average
 *
 * @verifies nffwlib-data-1@1
 */
TEST arming_test_random_word(
    void)
{
    const uint64_t ms = 1024 * UINT64_C(5000000);
    uint32_t word_0 = arming_test_word(0, ms);
    uint32_t word_1 = arming_test_word(1, ms);
    int valid[2] = {0, 0};
    prng_t prng;
    int i;

    prng_init(&prng, 4);
    for (i = 0; i < 1 << 28; i++) {
        uint32_t word = prng_get(&prng);
        arming_permit_t permit = arming_test_permit(word, word_1);

        valid[0] += arming_is_valid_at(&permit, arming_test_ms(ms + 500));
        permit = arming_test_permit(word_0, word);
        valid[1] += arming_is_valid_at(&permit, arming_test_ms(ms));
    }
    ASSERT(valid[0] <= 30);
    ASSERT(valid[1] <= 3);
    PASS();
}

/**
 * The versions that read the model time
 *
 * @verifies nffwlib-age-2@1
 */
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
    RUN_TEST(arming_test_wrap);
    RUN_TEST(arming_test_torn);
    RUN_TEST(arming_test_mixed);
    RUN_TEST(arming_test_revoke);
    RUN_TEST(arming_test_reference);
    RUN_TEST(arming_test_never_valid);
    RUN_TEST(arming_test_bits);
    RUN_TEST(arming_test_random);
    RUN_TEST(arming_test_random_word);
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
