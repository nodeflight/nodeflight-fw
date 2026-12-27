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

#define CRC16_POLY_CCITT 0x1021

/* x^8 + x^7 + x^6 + x^4 + x^2 + 1, also named CRC-8/DVB-S2 */
#define CRC8_POLY_DVB_S2 0xd5

uint8_t crc8(
    const uint8_t *buf,
    int len,
    uint8_t iv,
    uint8_t poly);

uint16_t crc16(
    const uint8_t *buf,
    int len,
    uint16_t iv,
    uint16_t poly);
