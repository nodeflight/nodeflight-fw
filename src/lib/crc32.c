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

#include "lib/crc32.h"

/* The CRC of each nibble, reflected polynomial 0xedb88320: 64 bytes instead of 1 KiB for a byte table */
static const uint32_t crc32_table[16] = {
    0x00000000,
    0x1db71064,
    0x3b6e20c8,
    0x26d930ac,
    0x76dc4190,
    0x6b6b51f4,
    0x4db26158,
    0x5005713c,
    0xedb88320,
    0xf00f9344,
    0xd6d6a3e8,
    0xcb61b38c,
    0x9b64c2b0,
    0x86d3d2d4,
    0xa00ae278,
    0xbdbdf21c};

uint32_t crc32_update(
    uint32_t crc,
    const uint8_t *buf,
    uint32_t len)
{
    /* The initial value and the final XOR are 0xffffffff: inverting at both ends lets a result continue */
    crc = ~crc;
#if defined(__clang__)
    /* Unrolled, the function takes 310 bytes instead of 84 on the Cortex-M7, a speed NFCP does not need */
#pragma clang loop unroll(disable)
#endif
    while (len-- > 0) {
        crc ^= *buf++;
        crc = (crc >> 4) ^ crc32_table[crc & 0x0f];
        crc = (crc >> 4) ^ crc32_table[crc & 0x0f];
    }
    return ~crc;
}
