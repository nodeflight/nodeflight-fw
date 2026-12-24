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

#pragma once

#include <stdint.h>

/*
 * Pseudo-random generator with caller-owned state. Deterministic and constant time, with no shared resource: the
 * same seed gives the same sequence, and a step takes the same number of cycles. Not cryptographic: the output is
 * predictable from the state.
 *
 * A prng_t is not safe to share between tasks without a lock. Each user owns its own.
 */

typedef struct {
    uint64_t state;
} prng_t;

/**
 * Sets the state of a generator from a seed
 *
 * Any seed is valid, zero included. The same seed gives the same sequence.
 */
void prng_init(
    prng_t *prng,
    uint64_t seed);

/**
 * Mixes a word of entropy into the state of a generator
 *
 * Use: prng_init() with a constant or a stored seed, prng_absorb() for each word of entropy, then prng_get(). Also
 * valid between prng_get() calls, to add entropy at run time. The mix is a bijection of the 64-bit state, so
 * absorbing a word keeps the entropy that the state already holds. Deterministic: the same seed and words give the
 * same sequence.
 */
void prng_absorb(
    prng_t *prng,
    uint32_t value);

/**
 * Steps the generator and returns the next 32-bit word
 *
 * Constant time. Not cryptographic.
 */
uint32_t prng_get(
    prng_t *prng);
