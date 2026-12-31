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
 * Checks lib/heartbeat.c: the age of a heartbeat, and that wrong data and permits to arm are never one. arming_test.c
 * checks the scrambling, which both share, against a second implementation.
 *
 * @program-verifies nffwlib-age-3@1
 * @program-verifies nffwlib-data-2@1
 */

#include "lib/arming.h"
#include "lib/heartbeat.h"
#include "lib/prng.h"

#include "greatest.h"

#include <stddef.h>
#include <stdlib.h>

#define HEARTBEAT_TEST_COUNT(_array) (sizeof(_array) / sizeof((_array)[0]))

/* The first word repeats after this time, in milliseconds */
#define HEARTBEAT_TEST_WRAP (UINT64_C(1) << 32)
/* Both words repeat after this time, 139 years */
#define HEARTBEAT_TEST_REPEAT (UINT64_C(1) << 42)

/* Times of issue in milliseconds: around 0 and the wraps of both words, and some between */
static const uint64_t heartbeat_test_times[] = {
    0,
    1,
    200,
    59999,
    60000,
    12345678,
    0x7fffffff,
    0x80000000,
    0xffff15a0,
    0xffffffff,
    0x100000000,
    0x3ffffff15a0,
    0x3ffffffffff,
};

static const uint32_t heartbeat_test_ages[] = {1, 2, 10, 200, 1000, HEARTBEAT_AGE_MAX_MS};

static model_time_t heartbeat_test_ms(
    uint64_t ms)
{
    return (model_time_t) {.us = ms * 1000};
}

static uint64_t heartbeat_test_random_ms(
    prng_t *prng)
{
    uint64_t high = prng_get(prng);

    return (high << 32 | prng_get(prng)) % HEARTBEAT_TEST_REPEAT;
}

static heartbeat_t heartbeat_test_words(
    uint32_t word_0,
    uint32_t word_1)
{
    heartbeat_t heartbeat;

    rtos_atomic_u32_store(&heartbeat.words[0], word_0);
    rtos_atomic_u32_store(&heartbeat.words[1], word_1);
    return heartbeat;
}

static uint32_t heartbeat_test_word(
    int index,
    uint64_t ms)
{
    heartbeat_t heartbeat;

    heartbeat_issue_at(&heartbeat, heartbeat_test_ms(ms));
    return rtos_atomic_u32_load(&heartbeat.words[index]);
}

/**
 * Younger than the age from the issue on, across the wraps of the words, and not before the issue
 *
 * @verifies nffwlib-age-4@2
 */
TEST heartbeat_test_age(
    void)
{
    size_t i;
    size_t k;

    for (i = 0; i < HEARTBEAT_TEST_COUNT(heartbeat_test_times); i++) {
        uint64_t ms = heartbeat_test_times[i];
        heartbeat_t heartbeat;

        heartbeat_issue_at(&heartbeat, heartbeat_test_ms(ms));
        for (k = 0; k < HEARTBEAT_TEST_COUNT(heartbeat_test_ages); k++) {
            uint32_t max = heartbeat_test_ages[k];
            uint32_t age;

            for (age = 0; age < 2 * max; age++) {
                ASSERT_EQ(age < max, heartbeat_is_younger_at(&heartbeat, max, heartbeat_test_ms(ms + age)));
            }
            for (age = 1; age < 2 * max && age <= ms; age++) {
                ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, max, heartbeat_test_ms(ms - age)));
            }
            ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, max, heartbeat_test_ms(ms + 0x80000000)));
        }
        heartbeat_revoke(&heartbeat);
        ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, heartbeat_test_ms(ms)));
    }
    PASS();
}

/* Microseconds within the milliseconds: false from the exact age on, true until a millisecond before it */
TEST heartbeat_test_age_us(
    void)
{
    uint64_t issue_us;
    uint64_t age_us;

    for (issue_us = 5000; issue_us < 7000; issue_us += 37) {
        heartbeat_t heartbeat;

        heartbeat_issue_at(&heartbeat, (model_time_t) {.us = issue_us});
        for (age_us = 0; age_us < 12000; age_us++) {
            bool younger = heartbeat_is_younger_at(&heartbeat, 10, (model_time_t) {.us = issue_us + age_us});

            ASSERT(age_us < 10000 || !younger);
            ASSERT(age_us > 9000 || younger);
        }
    }
    PASS();
}

/**
 * A heartbeat that is too old stays so until both words repeat: at each wrap of the first one, the second one tells
 *
 * @verifies nffwlib-age-4@2
 */
TEST heartbeat_test_wrap(
    void)
{
    size_t i;

    for (i = 0; i < HEARTBEAT_TEST_COUNT(heartbeat_test_times); i++) {
        uint64_t ms = heartbeat_test_times[i];
        heartbeat_t heartbeat;
        uint64_t age;

        heartbeat_issue_at(&heartbeat, heartbeat_test_ms(ms));
        for (age = HEARTBEAT_TEST_WRAP; age < HEARTBEAT_TEST_REPEAT; age += HEARTBEAT_TEST_WRAP) {
            uint64_t k;

            for (k = 0; k <= HEARTBEAT_AGE_MAX_MS; k += 100) {
                model_time_t now = heartbeat_test_ms(ms + age + k);

                ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, 1, now));
                ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, now));
            }
        }
    }
    PASS();
}

/**
 * The null heartbeat, at every time of the 139 years, in steps below the age
 *
 * @verifies nffwlib-data-1@1
 */
TEST heartbeat_test_never_issued(
    void)
{
    static heartbeat_t heartbeat;
    uint64_t ms;

    for (ms = 0; ms < HEARTBEAT_TEST_REPEAT; ms += HEARTBEAT_AGE_MAX_MS / 2) {
        ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, heartbeat_test_ms(ms)));
    }
    PASS();
}

/* An issuer that is interrupted between the words */
TEST heartbeat_test_torn(
    void)
{
    uint32_t old_0 = heartbeat_test_word(0, 1000);
    uint32_t old_1 = heartbeat_test_word(1, 1000);
    heartbeat_t heartbeat = heartbeat_test_words(heartbeat_test_word(0, 1009), old_1);

    /* Issued again: as old as the first word. The issuer ran at its time */
    ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, 10, heartbeat_test_ms(1008)));
    ASSERT(heartbeat_is_younger_at(&heartbeat, 10, heartbeat_test_ms(1009)));
    ASSERT(heartbeat_is_younger_at(&heartbeat, 10, heartbeat_test_ms(1018)));
    ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, 10, heartbeat_test_ms(1019)));
    /* After a longer stop, the second word is too old */
    heartbeat = heartbeat_test_words(heartbeat_test_word(0, 3000), old_1);
    ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, 10, heartbeat_test_ms(3000)));
    /* Revoked: one word is enough, whichever */
    heartbeat = heartbeat_test_words(0, old_1);
    ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, heartbeat_test_ms(1000)));
    heartbeat = heartbeat_test_words(old_0, 0);
    ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, heartbeat_test_ms(1000)));
    PASS();
}

/**
 * A reader between the two words of a renewal, or a renewal between the two of a reader: the state before or after it,
 * for each time from the issue before up to 3 s, and up to twice the age after the renewal
 *
 * @verifies nffwlib-data-3@1
 */
TEST heartbeat_test_mixed(
    void)
{
    const uint64_t old_ms = 5000;
    uint64_t new_ms;
    uint64_t ms;

    for (new_ms = old_ms; new_ms <= old_ms + 3000; new_ms++) {
        heartbeat_t before = heartbeat_test_words(heartbeat_test_word(0, old_ms), heartbeat_test_word(1, old_ms));
        heartbeat_t after = heartbeat_test_words(heartbeat_test_word(0, new_ms), heartbeat_test_word(1, new_ms));
        heartbeat_t half = heartbeat_test_words(heartbeat_test_word(0, new_ms), heartbeat_test_word(1, old_ms));
        heartbeat_t other_half = heartbeat_test_words(heartbeat_test_word(0, old_ms), heartbeat_test_word(1, new_ms));

        for (ms = new_ms; ms < new_ms + 2 * 200; ms++) {
            bool was = heartbeat_is_younger_at(&before, 200, heartbeat_test_ms(ms));
            bool is = heartbeat_is_younger_at(&after, 200, heartbeat_test_ms(ms));

            ASSERT(
                heartbeat_is_younger_at(&half, 200, heartbeat_test_ms(ms)) == was ||
                heartbeat_is_younger_at(&half, 200, heartbeat_test_ms(ms)) == is);
            ASSERT(
                heartbeat_is_younger_at(&other_half, 200, heartbeat_test_ms(ms)) == was ||
                heartbeat_is_younger_at(&other_half, 200, heartbeat_test_ms(ms)) == is);
        }
    }
    PASS();
}

static int heartbeat_test_compare(
    const void *a,
    const void *b)
{
    uint32_t left = *(const uint32_t *) a;
    uint32_t right = *(const uint32_t *) b;

    return (left > right) - (left < right);
}

/**
 * One word replaced by a random one, at the time of issue and with the largest age
 *
 * The first word is young for exactly the 60000 words of the milliseconds within the age: a chance of 1 in 71582. The
 * trials find no other word that is young. The second one has the chance 60 / 2^32.
 *
 * @verifies nffwlib-data-1@1
 */
TEST heartbeat_test_random_word(
    void)
{
    static uint32_t young[HEARTBEAT_AGE_MAX_MS];
    const uint64_t ms = 1024 * UINT64_C(5000000);
    model_time_t now = heartbeat_test_ms(ms);
    uint32_t word_0 = heartbeat_test_word(0, ms);
    uint32_t word_1 = heartbeat_test_word(1, ms);
    int count = 0;
    int count_1 = 0;
    prng_t prng;
    int i;

    for (i = 0; i < HEARTBEAT_AGE_MAX_MS; i++) {
        young[i] = heartbeat_test_word(0, ms - (uint64_t) i);
    }
    qsort(young, HEARTBEAT_AGE_MAX_MS, sizeof(young[0]), heartbeat_test_compare);

    prng_init(&prng, 3);
    for (i = 0; i < 1 << 26; i++) {
        uint32_t word = prng_get(&prng);
        heartbeat_t heartbeat = heartbeat_test_words(word, word_1);

        if (heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, now)) {
            ASSERT(bsearch(&word, young, HEARTBEAT_AGE_MAX_MS, sizeof(young[0]), heartbeat_test_compare) != NULL);
            count++;
        }
        heartbeat = heartbeat_test_words(word_0, word);
        count_1 += heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, now);
    }
    /* 937 on average */
    ASSERT_IN_RANGE(937, count, 150);
    ASSERT(count_1 <= 10);
    PASS();
}

/*
 * One bit of a young heartbeat changes: refused at an age of 200 ms. Of one that is too old, in one or in both words:
 * too old at any age in these trials, so damage hardly ever revives a stopped schedule
 */
TEST heartbeat_test_damaged(
    void)
{
    prng_t prng;
    int trial;

    prng_init(&prng, 1);
    for (trial = 0; trial < 1000; trial++) {
        uint64_t ms = heartbeat_test_random_ms(&prng);
        model_time_t old = heartbeat_test_ms(ms + HEARTBEAT_AGE_MAX_MS + prng_get(&prng) % 100000);
        uint32_t word_0 = heartbeat_test_word(0, ms);
        uint32_t word_1 = heartbeat_test_word(1, ms);
        int i;
        int k;

        for (i = 0; i < 32; i++) {
            uint32_t flip_0 = word_0 ^ (UINT32_C(1) << i);
            heartbeat_t heartbeat = heartbeat_test_words(flip_0, word_1);

            ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, 200, heartbeat_test_ms(ms)));
            ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, old));
            heartbeat = heartbeat_test_words(word_0, word_1 ^ (UINT32_C(1) << i));
            ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, 200, heartbeat_test_ms(ms)));
            ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, old));
            for (k = 0; k < 32; k++) {
                heartbeat = heartbeat_test_words(flip_0, word_1 ^ (UINT32_C(1) << k));
                ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, old));
            }
        }
    }
    PASS();
}

/*
 * The words of a permit in a heartbeat, and those of a heartbeat in a permit, at the time of issue and at the times
 * that one of the words stands for: the xor of the keys moves the time of issue. Bits 10 to 31 of the milliseconds are
 * in both words, and there the times are more than the largest age apart
 */
TEST heartbeat_test_no_permit(
    void)
{
    static const uint32_t moves[2] = {0x5ba9d417 ^ 0xcdb310b5, 0xc2a75e39 ^ 0x14bddfa8};
    prng_t prng;
    int i;
    int k;

    prng_init(&prng, 2);
    for (i = 0; i < 1000000; i++) {
        uint64_t ms = heartbeat_test_random_ms(&prng);
        uint32_t moved_ms = (uint32_t) ms ^ moves[0];
        uint32_t moved_block = (uint32_t) (ms / 1024) ^ moves[1];
        /* The first word at its time in the 2^32 ms of the second one, and the second one at its time */
        uint64_t times[3] = {ms, (uint64_t) (moved_block >> 22) << 32 | moved_ms, (uint64_t) moved_block * 1024};
        uint32_t apart = ((moved_ms >> 10) - moved_block) & 0x3fffff;
        arming_permit_t permit;
        heartbeat_t heartbeat;

        ASSERT(apart > HEARTBEAT_AGE_MAX_MS / 1024 + 1 && 0x400000 - apart > HEARTBEAT_AGE_MAX_MS / 1024 + 1);
        arming_issue_at(&permit, heartbeat_test_ms(ms));
        heartbeat = heartbeat_test_words(
            rtos_atomic_u32_load(&permit.words[0]), rtos_atomic_u32_load(&permit.words[1]));
        for (k = 0; k < 3; k++) {
            ASSERT_FALSE(heartbeat_is_younger_at(&heartbeat, HEARTBEAT_AGE_MAX_MS, heartbeat_test_ms(times[k] + 100)));
        }
        heartbeat_issue_at(&heartbeat, heartbeat_test_ms(ms));
        rtos_atomic_u32_store(&permit.words[0], rtos_atomic_u32_load(&heartbeat.words[0]));
        rtos_atomic_u32_store(&permit.words[1], rtos_atomic_u32_load(&heartbeat.words[1]));
        for (k = 0; k < 3; k++) {
            ASSERT_FALSE(arming_is_valid_at(&permit, heartbeat_test_ms(times[k] + 100)));
        }
    }
    PASS();
}

/* The versions that read the model time */
TEST heartbeat_test_now(
    void)
{
    static heartbeat_t heartbeat;

    ASSERT_FALSE(heartbeat_is_younger(&heartbeat, HEARTBEAT_AGE_MAX_MS));
    heartbeat_issue(&heartbeat);
    ASSERT(heartbeat_is_younger(&heartbeat, HEARTBEAT_AGE_MAX_MS));
    heartbeat_revoke(&heartbeat);
    ASSERT_FALSE(heartbeat_is_younger(&heartbeat, HEARTBEAT_AGE_MAX_MS));
    PASS();
}

SUITE(heartbeat_suite)
{
    RUN_TEST(heartbeat_test_age);
    RUN_TEST(heartbeat_test_age_us);
    RUN_TEST(heartbeat_test_wrap);
    RUN_TEST(heartbeat_test_never_issued);
    RUN_TEST(heartbeat_test_torn);
    RUN_TEST(heartbeat_test_mixed);
    RUN_TEST(heartbeat_test_random_word);
    RUN_TEST(heartbeat_test_damaged);
    RUN_TEST(heartbeat_test_no_permit);
    RUN_TEST(heartbeat_test_now);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(heartbeat_suite);
    GREATEST_MAIN_END();
}
