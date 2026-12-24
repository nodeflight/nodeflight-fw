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

#include "lib/prng.h"

/*
 * splitmix64 (Steele, Lea, Flood, "Fast splittable pseudorandom number generators", OOPSLA 2014): a 64-bit state
 * stepped by the golden ratio, the output through Stafford's variant 13 of the MurmurHash3 finalizer. Passes
 * BigCrush, needs no tables.
 */
#define PRNG_GOLDEN UINT64_C(0x9e3779b97f4a7c15)

/* Stafford's variant 13 of the MurmurHash3 finalizer, the output function of splitmix64 */
static uint64_t prng_mix(
    uint64_t z)
{
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

void prng_init(
    prng_t *prng,
    uint64_t seed)
{
    prng->state = seed;
}

void prng_absorb(
    prng_t *prng,
    uint32_t value)
{
    prng->state = prng_mix(prng->state ^ value);
}

uint32_t prng_get(
    prng_t *prng)
{
    prng->state += PRNG_GOLDEN;
    return (uint32_t) (prng_mix(prng->state) >> 32);
}
