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

#include "lib/clkdiv.h"

bool clkdiv_find(
    uint32_t clock_hz,
    uint32_t frequency_hz,
    const clkdiv_range_t *range,
    clkdiv_t *found)
{
    uint32_t wanted;
    uint32_t divider;
    uint64_t closest = UINT64_MAX;

    if (frequency_hz == 0) {
        return false;
    }
    wanted = (uint32_t) (((uint64_t) clock_hz + frequency_hz / 2) / frequency_hz);

    /* Smaller dividers give a period above the maximum */
    divider = wanted / range->period_ticks_max;
    if (divider < range->divider_min) {
        divider = range->divider_min;
    }
    for (; divider <= range->divider_max && closest != 0; divider++) {
        uint32_t period_ticks = (uint32_t) (((uint64_t) wanted + divider / 2) / divider);
        uint64_t product = (uint64_t) divider * period_ticks;
        uint64_t error = product > wanted ? product - wanted : wanted - product;

        if (period_ticks > range->period_ticks_max) {
            continue;
        }
        if (period_ticks < range->period_ticks_min) {
            break;
        }
        if (error < closest) {
            closest = error;
            *found = (clkdiv_t) {.divider = divider, .period_ticks = period_ticks};
        }
    }
    return closest != UINT64_MAX;
}

bool clkdiv_is_in_range(
    const clkdiv_t *clkdiv,
    const clkdiv_range_t *range)
{
    return clkdiv->divider >= range->divider_min && clkdiv->divider <= range->divider_max &&
           clkdiv->period_ticks >= range->period_ticks_min && clkdiv->period_ticks <= range->period_ticks_max;
}

uint64_t clkdiv_rate_centihz(
    uint32_t clock_hz,
    const clkdiv_t *clkdiv)
{
    uint64_t ticks = (uint64_t) clkdiv->divider * clkdiv->period_ticks;

    return ((uint64_t) clock_hz * 100 + ticks / 2) / ticks;
}

float clkdiv_period_sec(
    uint32_t clock_hz,
    const clkdiv_t *clkdiv)
{
    return (float) ((uint64_t) clkdiv->divider * clkdiv->period_ticks) / (float) clock_hz;
}
