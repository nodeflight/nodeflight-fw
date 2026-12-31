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

/*
 * Checks lib/crc.c: CRC-16 with the CCITT polynomial, initial value 0 (CRC-16/XMODEM), and CRC-8/DVB-S2.
 *
 * @program-verifies nffwlib-std-1@1
 */

#include "lib/crc.h"

#include "greatest.h"

#include <stddef.h>

TEST crc_test_bytes(
    void)
{
    ASSERT_EQ_FMT(0x0d03, crc16((const uint8_t[]) {0x01, 0x02, 0x03, 0x04}, 4, 0, CRC16_POLY_CCITT), "0x%04x");
    PASS();
}

TEST crc_test_empty(
    void)
{
    ASSERT_EQ_FMT(0x0000, crc16(NULL, 0, 0, CRC16_POLY_CCITT), "0x%04x");
    PASS();
}

SUITE(crc16_ccitt)
{
    RUN_TEST(crc_test_bytes);
    RUN_TEST(crc_test_empty);
}

/* 0xbc is the check value of CRC-8/DVB-S2 over "123456789" */
TEST crc_test_crc8(
    void)
{
    ASSERT_EQ_FMT(0xbc, crc8((const uint8_t *) "123456789", 9, 0, CRC8_POLY_DVB_S2), "0x%02x");
    ASSERT_EQ_FMT(0x00, crc8(NULL, 0, 0, CRC8_POLY_DVB_S2), "0x%02x");
    PASS();
}

SUITE(crc8_dvb_s2)
{
    RUN_TEST(crc_test_crc8);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(crc16_ccitt);
    RUN_SUITE(crc8_dvb_s2);
    GREATEST_MAIN_END();
}
