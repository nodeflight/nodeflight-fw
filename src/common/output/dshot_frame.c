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

#include "common/output/dshot_frame.h"

/* Bits between two edges of an answer: the code has at most two 0 after a 1 */
#define DSHOT_FRAME_ANSWER_RUN_MAX 3

/* Answer of an ESC whose motor is at rest: the longest period */
#define DSHOT_FRAME_ANSWER_REST 0x0fff

/* Electrical angle of 1 revolution per microsecond, in rad/s */
#define DSHOT_FRAME_RAD_US_PER_S 6283185.307f

/* Not a nibble */
#define DSHOT_FRAME_NO_NIBBLE 0xff
#define XX                    DSHOT_FRAME_NO_NIBBLE

/* The nibble of each code of 5 bits */
static const uint8_t dshot_frame_nibbles[32] = {
    XX, XX, XX, XX, XX, XX, XX, XX, XX, 9, 10, 11, XX, 13, 14, 15,
    XX, XX, 2,  3,  XX, 5,  6,  7,  XX, 0, 8,  1,  XX, 4,  12, XX,
};
#undef XX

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

uint16_t dshot_frame_encode_bidirectional(
    uint16_t value)
{
    return dshot_frame_encode(value) ^ 0x0f;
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

/**
 * Decodes the 20 bits of the code: 4 nibbles, the last one the inverted checksum of the others
 */
static bool dshot_frame_decode_code(
    uint32_t code,
    uint16_t *answer)
{
    uint16_t data = 0;
    int shift;

    for (shift = 15; shift >= 0; shift -= 5) {
        uint8_t nibble = dshot_frame_nibbles[(code >> shift) & 0x1f];
        if (nibble == DSHOT_FRAME_NO_NIBBLE) {
            return false;
        }
        data = (data << 4) | nibble;
    }
    if (((data ^ (data >> 4) ^ (data >> 8) ^ (data >> 12)) & 0x0f) != 0x0f) {
        return false;
    }
    *answer = data >> 4;
    return true;
}

bool dshot_frame_decode_answer(
    const uint32_t *widths,
    int count,
    uint32_t period_ticks,
    uint16_t *answer)
{
    /* The code has a 1 for each edge and a 0 for a bit without. The first edge is the start bit, bit 20 */
    uint32_t code = 0;
    int bits = 0;
    int i;

    for (i = 0; i < count && bits < DSHOT_FRAME_ANSWER_BITS; i++) {
        uint32_t run;

        /* 5 bits of the answer. The product below may overflow for a longer width */
        if (widths[i] >= 4 * period_ticks) {
            return false;
        }
        /* The width / (4/5 period_ticks), rounded */
        run = (5 * widths[i] + 2 * period_ticks) / (4 * period_ticks);
        if (run < 1 || run > DSHOT_FRAME_ANSWER_RUN_MAX) {
            return false;
        }
        code = ((code << 1) | 1) << (run - 1);
        bits += run;
    }

    if (bits < DSHOT_FRAME_ANSWER_BITS) {
        int run = DSHOT_FRAME_ANSWER_BITS - bits;
        /* The last bits have no edge at their end only where they are high, as the idle line: after an odd count */
        if (count < 1 || count % 2 == 0 || run > DSHOT_FRAME_ANSWER_RUN_MAX) {
            return false;
        }
        code = ((code << 1) | 1) << (run - 1);
        bits += run;
    }
    if (bits != DSHOT_FRAME_ANSWER_BITS) {
        return false;
    }
    return dshot_frame_decode_code(code, answer);
}

bool dshot_frame_get_speed(
    uint16_t answer,
    float *speed)
{
    /* The period of an electrical revolution in us: 3 bits exponent, 9 bits mantissa */
    uint32_t exponent = answer >> 9;
    uint32_t mantissa = answer & 0x01ff;

    if (answer == DSHOT_FRAME_ANSWER_REST) {
        *speed = 0.0f;
        return true;
    }
    /* An ESC sends the smallest exponent that fits, so a period with an exponent has the highest bit of the mantissa
     * set. Extended telemetry uses the other values. */
    if (mantissa == 0 || (exponent != 0 && (mantissa & 0x0100) == 0)) {
        return false;
    }
    *speed = DSHOT_FRAME_RAD_US_PER_S / (float) (mantissa << exponent);
    return true;
}
