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

#include "fundamentals/math/integral.h"

/* With these rules, the compiler may take the lost part as 0, and removes it */
#ifdef __FAST_MATH__
#error "integral.c needs the rounding of IEEE 754, without -ffast-math"
#endif

void integral_set(
    integral_t *integral,
    float value)
{
    integral->sum = value;
    integral->lost = 0.0f;
}

void integral_add(
    integral_t *integral,
    float step)
{
    const float old = integral->sum;
    const float add = step + integral->lost;
    const float sum = old + add;
    /*
     * The two-sum of Knuth: the exact error of the addition, also for a step that is larger than the sum, and without a
     * branch on their sizes
     */
    const float used = sum - old;
    const float lost = (old - (sum - used)) + (add - used);

    integral->sum = sum;
    /* NaN if the sum is not finite, and only NaN differs from itself. isnan() is a call of a library function here */
    integral->lost = (lost == lost) ? lost : 0.0f;
}
