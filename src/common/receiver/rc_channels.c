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

#include "common/receiver/rc_channels.h"

#define RC_CHANNELS_BITS 11

/*
 * Full travel is 172 to 1811 in ExpressLRS (https://github.com/ExpressLRS/ExpressLRS at 11d9fc1, crsf_protocol.h,
 * CRSF_CHANNEL_VALUE_STD_MIN and _STD_MAX), and 173 to 1811 in EdgeTX (https://github.com/EdgeTX/edgetx at dd029bc,
 * pulses/sbus.cpp). With 819 for both directions, both reach -1.
 */
#define RC_CHANNELS_RAW_CENTER 992
#define RC_CHANNELS_RAW_TRAVEL 819

static float rc_channels_scale(
    uint16_t raw)
{
    int16_t offset = (int16_t) raw - RC_CHANNELS_RAW_CENTER;

    if (offset <= -RC_CHANNELS_RAW_TRAVEL) {
        return -1.0f;
    }
    if (offset >= RC_CHANNELS_RAW_TRAVEL) {
        return 1.0f;
    }
    return (float) offset / RC_CHANNELS_RAW_TRAVEL;
}

void rc_channels_decode(
    float *channels,
    const uint8_t *packed)
{
    uint32_t bits = 0;
    uint8_t bit_count = 0;
    uint8_t i;

    for (i = 0; i < RC_CHANNELS_COUNT; i++) {
        while (bit_count < RC_CHANNELS_BITS) {
            bits |= (uint32_t) *packed++ << bit_count;
            bit_count += 8;
        }
        channels[i] = rc_channels_scale(bits & ((1 << RC_CHANNELS_BITS) - 1));
        bits >>= RC_CHANNELS_BITS;
        bit_count -= RC_CHANNELS_BITS;
    }
}
