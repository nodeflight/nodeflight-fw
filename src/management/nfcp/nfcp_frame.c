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

#include "management/nfcp/nfcp_frame.h"

#include "lib/crc.h"
#include "lib/hdlc.h"

/**
 * Disables the check of incoming CRCs. Never to be checked in with 1. Lets a common serial terminal in hex mode send
 * packets.
 */
#define NFCP_FRAME_DEBUG_DISABLE_CRC_CHECK 0

/* Not 0: the CRC over a packet and its CRC is 0, so a lost frame boundary or 0x00 before a frame would pass the check */
#define NFCP_FRAME_CRC_INIT 0xffff

int nfcp_frame_encode(
    uint8_t *buf,
    int len)
{
    uint16_t crc = crc16(buf, len, NFCP_FRAME_CRC_INIT, CRC16_POLY_CCITT);
    buf[len++] = (crc >> 8) & 0xff;
    buf[len++] = (crc >> 0) & 0xff;
    return hdlc_frame_stuff(buf, len);
}

int nfcp_frame_decode(
    uint8_t *buf,
    int len)
{
    len = hdlc_frame_unstuff(buf, len);
    if (len < 2) {
        return -1;
    }
    len -= 2;
#if NFCP_FRAME_DEBUG_DISABLE_CRC_CHECK
#pragma message "NFCP_FRAME_DEBUG_DISABLE_CRC_CHECK is enabled"
#else
    uint16_t crc = crc16(buf, len, NFCP_FRAME_CRC_INIT, CRC16_POLY_CCITT);
    if (buf[len] != ((crc >> 8) & 0xff) || buf[len + 1] != ((crc >> 0) & 0xff)) {
        return -1;
    }
#endif
    return len;
}
