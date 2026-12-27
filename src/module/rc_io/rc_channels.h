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

#define RC_CHANNELS_COUNT 16
/* Of the packed channels, in bytes */
#define RC_CHANNELS_SIZE 22

/**
 * Decodes 16 packed channels of 11 bits, the first one in the low bits of the first byte, as CRSF and F.Port have them
 *
 * Full travel gives -1 to 1 and the center exactly 0. Values outside are clamped.
 *
 * @param channels RC_CHANNELS_COUNT values
 * @param packed RC_CHANNELS_SIZE bytes
 */
void rc_channels_decode(
    float *channels,
    const uint8_t *packed);
