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

/*
 * The framing of NFCP on byte streams, docs/nfcp-specification.md section 4: the CRC-16/IBM-3740 of the packet,
 * appended MSB first, byte stuffing, and the frame boundary at the end.
 */

/**
 * Frames a packet in place
 *
 * @param buf the packet; holds (len + 2) * 2 + 1 bytes, the frame of a packet whose bytes all need escaping
 * @return the length of the frame
 */
int nfcp_frame_encode(
    uint8_t *buf,
    int len);

/**
 * Unframes a received frame in place: unstuffs it, then checks and strips the CRC
 *
 * @param len bytes of the frame, with or without its frame boundary
 * @return the length of the packet, or -1 for an abort sequence, a bad CRC or a frame of less than 2 bytes
 */
int nfcp_frame_decode(
    uint8_t *buf,
    int len);
