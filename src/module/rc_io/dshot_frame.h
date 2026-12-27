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

/* Bits of a frame, the most significant first on the wire */
#define DSHOT_FRAME_BITS 16

/* Values of a frame: 0 stops the motor, 1 to 47 are commands, 48 to 2047 throttle */
#define DSHOT_FRAME_STOP         0
#define DSHOT_FRAME_THROTTLE_MIN 48
#define DSHOT_FRAME_THROTTLE_MAX 2047

/**
 * Returns the value for a throttle: 0 gives DSHOT_FRAME_THROTTLE_MIN and 1 DSHOT_FRAME_THROTTLE_MAX
 *
 * A throttle outside 0 to 1 is clamped. A NaN gives DSHOT_FRAME_STOP.
 */
uint16_t dshot_frame_throttle(float throttle);

/**
 * Returns the frame of a value: 11 bits value, the telemetry request 0 and 4 bits checksum
 *
 * @param value 0 to 2047
 */
uint16_t dshot_frame_encode(uint16_t value);

/**
 * Converts a frame to the pulse widths of its bits: 3/4 of the period for a 1 and 3/8 for a 0
 *
 * @param widths DSHOT_FRAME_BITS widths, in the unit of period_ticks
 * @param period_ticks time of a bit
 */
void dshot_frame_get_widths(
    uint16_t frame,
    uint32_t *widths,
    uint32_t period_ticks);
