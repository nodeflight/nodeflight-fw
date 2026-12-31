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

#include "lib/stamp.h"

#include "integration/fast_code.h"

/* The second word counts blocks of 2^10 ms */
#define STAMP_BLOCK_BITS 10
#define STAMP_BLOCK_MS   (1U << STAMP_BLOCK_BITS)

typedef struct stamp_scramble_s stamp_scramble_t;

/*
 * A reversible function of 32 bits: xor with the key of the word, then xorshifts and multiplications, which spread
 * each bit over the whole word. A word of 0 is the time of the key.
 */
struct stamp_scramble_s {
    uint32_t factor_1;
    uint32_t factor_2;
    /* Multiplied with its factor, 1 modulo 2^32 */
    uint32_t inverse_1;
    uint32_t inverse_2;
};

/* One for each word */
static const stamp_scramble_t stamp_scrambles[2] = {
    {.factor_1 = 0x85ebca6b, .factor_2 = 0xc2b2ae35, .inverse_1 = 0xa5cb9243, .inverse_2 = 0x7ed1b41d},
    {.factor_1 = 0x21f0aaad, .factor_2 = 0x735a2d97, .inverse_1 = 0x333c4925, .inverse_2 = 0x97132227},
};

static inline uint32_t stamp_scramble(
    const stamp_scramble_t *scramble,
    uint32_t key,
    uint32_t time)
{
    uint32_t x = time ^ key;

    x = (x ^ (x >> 16)) * scramble->factor_1;
    x = (x ^ (x >> 15)) * scramble->factor_2;
    return x ^ (x >> 16);
}

static inline uint32_t stamp_unscramble(
    const stamp_scramble_t *scramble,
    uint32_t key,
    uint32_t word)
{
    uint32_t x = word;

    x = (x ^ (x >> 16)) * scramble->inverse_2;
    x = (x ^ (x >> 15) ^ (x >> 30)) * scramble->inverse_1;
    return x ^ (x >> 16) ^ key;
}

/**
 * Checks the age of both words, each modulo 2^32: a time of issue in the future has a huge age
 *
 * The first word decides to the millisecond, and is young again every 49.7 days. The second one tells these times
 * apart. Within the age, at most as many blocks begin as the age has, rounded up. A producer that is interrupted
 * between the words leaves a new one and an old one: valid from the new one on, unless the old one is too many blocks
 * behind.
 */
static bool stamp_is_fresh(
    uint32_t word_0,
    uint32_t word_1,
    const stamp_keys_t *keys,
    uint32_t age_ms,
    model_time_t now)
{
    uint64_t ms = model_time_get_ms(now);
    uint32_t block = (uint32_t) (ms >> STAMP_BLOCK_BITS);

    return (uint32_t) ms - stamp_unscramble(&stamp_scrambles[0], keys->words[0], word_0) < age_ms &&
           block - stamp_unscramble(&stamp_scrambles[1], keys->words[1], word_1) <=
               (age_ms + STAMP_BLOCK_MS - 1) / STAMP_BLOCK_MS;
}

FAST_CODE void stamp_write(
    rtos_atomic_u32_t words[2],
    const stamp_keys_t *keys,
    model_time_t now)
{
    uint64_t ms = model_time_get_ms(now);

    rtos_atomic_u32_store(&words[0], stamp_scramble(&stamp_scrambles[0], keys->words[0], (uint32_t) ms));
    rtos_atomic_u32_store(
        &words[1], stamp_scramble(&stamp_scrambles[1], keys->words[1], (uint32_t) (ms >> STAMP_BLOCK_BITS)));
}

FAST_CODE void stamp_clear(
    rtos_atomic_u32_t words[2])
{
    rtos_atomic_u32_store(&words[0], 0);
    rtos_atomic_u32_store(&words[1], 0);
}

FAST_CODE bool stamp_is_younger_at(
    const rtos_atomic_u32_t words[2],
    const stamp_keys_t *keys,
    uint32_t age_ms,
    model_time_t now)
{
    return stamp_is_fresh(rtos_atomic_u32_load(&words[0]), rtos_atomic_u32_load(&words[1]), keys, age_ms, now);
}

FAST_CODE bool stamp_is_younger(
    const rtos_atomic_u32_t words[2],
    const stamp_keys_t *keys,
    uint32_t age_ms)
{
    uint32_t word_0 = rtos_atomic_u32_load(&words[0]);
    uint32_t word_1 = rtos_atomic_u32_load(&words[1]);

    /* The time after the words: a producer that runs in between would otherwise issue in the future */
    rtos_compiler_barrier();
    return stamp_is_fresh(word_0, word_1, keys, age_ms, model_time_now());
}
