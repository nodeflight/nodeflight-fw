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

bool clkdiv_nearest(
    uint32_t clock_hz,
    uint32_t wanted_hz,
    uint32_t *divider)
{
    uint64_t nearest;

    if (wanted_hz == 0) {
        return false;
    }
    nearest = ((uint64_t) clock_hz + wanted_hz / 2) / wanted_hz;
    if (nearest > CLKDIV_MAX) {
        return false;
    }
    *divider = nearest == 0 ? 1 : (uint32_t) nearest;
    return true;
}

uint64_t clkdiv_rate_centihz(
    uint32_t clock_hz,
    uint32_t divider,
    uint32_t period_ticks)
{
    uint64_t ticks = (uint64_t) divider * period_ticks;

    return ((uint64_t) clock_hz * 100 + ticks / 2) / ticks;
}
