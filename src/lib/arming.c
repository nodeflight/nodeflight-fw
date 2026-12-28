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

#include "lib/arming.h"

typedef struct arming_scramble_s arming_scramble_t;

/*
 * A reversible function of 32 bits: xor with the key, then xorshifts and multiplications, which spread each bit over
 * the whole word. A word of 0 is the time key.
 */
struct arming_scramble_s {
    uint32_t key;
    uint32_t factor_1;
    uint32_t factor_2;
    /* Multiplied with its factor, 1 modulo 2^32 */
    uint32_t inverse_1;
    uint32_t inverse_2;
};

/* One for each word. The keys are 20 days apart, so the null permit is not valid at any time */
static const arming_scramble_t arming_scrambles[2] = {
    {.key = 0x5ba9d417,
     .factor_1 = 0x85ebca6b,
     .factor_2 = 0xc2b2ae35,
     .inverse_1 = 0xa5cb9243,
     .inverse_2 = 0x7ed1b41d},
    {.key = 0xc2a75e39,
     .factor_1 = 0x21f0aaad,
     .factor_2 = 0x735a2d97,
     .inverse_1 = 0x333c4925,
     .inverse_2 = 0x97132227},
};

static inline uint32_t arming_scramble(
    const arming_scramble_t *scramble,
    uint32_t tick)
{
    uint32_t x = tick ^ scramble->key;

    x = (x ^ (x >> 16)) * scramble->factor_1;
    x = (x ^ (x >> 15)) * scramble->factor_2;
    return x ^ (x >> 16);
}

static inline uint32_t arming_unscramble(
    const arming_scramble_t *scramble,
    uint32_t word)
{
    uint32_t x = word;

    x = (x ^ (x >> 16)) * scramble->inverse_2;
    x = (x ^ (x >> 15) ^ (x >> 30)) * scramble->inverse_1;
    return x ^ (x >> 16) ^ scramble->key;
}

/**
 * Checks the age of both words, modulo 2^32: a time of issue in the future has a huge age
 *
 * The words need not be equal. A producer that is interrupted between them leaves an old and a new one, both valid.
 */
static bool arming_is_fresh(
    uint32_t word_0,
    uint32_t word_1,
    uint32_t tick)
{
    uint32_t lifetime = (uint32_t) rtos_ms_to_ticks(ARMING_LIFETIME_MS);

    return tick - arming_unscramble(&arming_scrambles[0], word_0) < lifetime &&
           tick - arming_unscramble(&arming_scrambles[1], word_1) < lifetime;
}

void arming_issue_at(
    arming_permit_t *permit,
    uint32_t tick)
{
    rtos_atomic_u32_store(&permit->words[0], arming_scramble(&arming_scrambles[0], tick));
    rtos_atomic_u32_store(&permit->words[1], arming_scramble(&arming_scrambles[1], tick));
}

void arming_issue(
    arming_permit_t *permit)
{
    arming_issue_at(permit, (uint32_t) rtos_system_tick_count());
}

void arming_revoke(
    arming_permit_t *permit)
{
    rtos_atomic_u32_store(&permit->words[0], 0);
    rtos_atomic_u32_store(&permit->words[1], 0);
}

bool arming_is_valid_at(
    const arming_permit_t *permit,
    uint32_t tick)
{
    return arming_is_fresh(rtos_atomic_u32_load(&permit->words[0]), rtos_atomic_u32_load(&permit->words[1]), tick);
}

bool arming_is_valid(
    const arming_permit_t *permit)
{
    uint32_t word_0 = rtos_atomic_u32_load(&permit->words[0]);
    uint32_t word_1 = rtos_atomic_u32_load(&permit->words[1]);

    /* The tick after the words: a producer that runs in between would otherwise issue in the future of the tick */
    rtos_compiler_barrier();
    return arming_is_fresh(word_0, word_1, (uint32_t) rtos_system_tick_count());
}
