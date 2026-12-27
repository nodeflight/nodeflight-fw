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

#include <stdbool.h>
#include <stdint.h>

/* Bits of a frame, the most significant first on the wire */
#define DSHOT_FRAME_BITS 16

/* Values of a frame: 0 stops the motor, 1 to 47 are commands, 48 to 2047 throttle */
#define DSHOT_FRAME_STOP         0
#define DSHOT_FRAME_THROTTLE_MIN 48
#define DSHOT_FRAME_THROTTLE_MAX 2047

/* The answer of an ESC with bidirectional DShot: the bits on the wire, the first one low, and the most edges that they
 * have, with the return to the idle level */
#define DSHOT_FRAME_ANSWER_BITS      21
#define DSHOT_FRAME_ANSWER_EDGES_MAX 22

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
 * Returns the frame of a value for bidirectional DShot, which has the checksum inverted: an ESC tells the variant by it
 *
 * @param value 0 to 2047
 */
uint16_t dshot_frame_encode_bidirectional(uint16_t value);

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

/**
 * Decodes the answer of an ESC, which has bits of nominally 4/5 of the time of a bit of a frame
 *
 * The time between two edges is rounded to whole bits, at most 3 in a valid answer. So a bit of the ESC may be 16 %
 * longer or shorter; those of AM32 are 9 % longer on some chips. The checksum has 4 bits, so a disturbed answer can
 * pass with a wrong value.
 *
 * @param edges counter values at the edges of the line, both directions, from the first falling edge on
 * @param count number of edges
 * @param wrap_ticks counter values, the counter restarts at 0 after wrap_ticks - 1; more than 4 bits of the answer
 * @param period_ticks time of a bit of a frame, as for dshot_frame_get_widths()
 * @param answer receives the 12 bits before the checksum, if valid
 * @return false if the edges are not a valid answer
 */
bool dshot_frame_decode_answer(
    const uint32_t *edges,
    int count,
    uint32_t wrap_ticks,
    uint32_t period_ticks,
    uint16_t *answer);

/**
 * Converts an answer to the electrical speed of the motor: pole pairs times the mechanical speed
 *
 * @param speed receives the speed in rad/s, 0 for a motor at rest
 * @return false if the answer holds no speed: extended telemetry, such as a temperature
 */
bool dshot_frame_get_speed(
    uint16_t answer,
    float *speed);
