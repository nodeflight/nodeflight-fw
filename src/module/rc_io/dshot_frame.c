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

#include "module/rc_io/dshot_frame.h"

uint16_t dshot_frame_throttle(
    float throttle)
{
    /* Each compare is false for a NaN, which passes both and reaches the return at the end */
    if (throttle <= 0.0f) {
        return DSHOT_FRAME_THROTTLE_MIN;
    }
    if (throttle >= 1.0f) {
        return DSHOT_FRAME_THROTTLE_MAX;
    }
    if (throttle > 0.0f) {
        return DSHOT_FRAME_THROTTLE_MIN +
               (uint16_t) (throttle * (DSHOT_FRAME_THROTTLE_MAX - DSHOT_FRAME_THROTTLE_MIN) + 0.5f);
    }
    return DSHOT_FRAME_STOP;
}

uint16_t dshot_frame_encode(
    uint16_t value)
{
    /* The checksum covers the value and the telemetry request, three nibbles */
    uint16_t data = value << 1;

    return (data << 4) | ((data ^ (data >> 4) ^ (data >> 8)) & 0x0f);
}

void dshot_frame_get_widths(
    uint16_t frame,
    uint32_t *widths,
    uint32_t period_ticks)
{
    uint32_t width_1 = period_ticks * 3 / 4;
    uint32_t width_0 = period_ticks * 3 / 8;
    int i;

    for (i = 0; i < DSHOT_FRAME_BITS; i++) {
        widths[i] = (frame & (0x8000 >> i)) ? width_1 : width_0;
    }
}
