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
 * Checks lib/crc32.c: CRC-32/ISO-HDLC, its check value, 0 bytes, and a stream fed in uneven pieces.
 *
 * @program-verifies nffwlib-std-1@1
 */

#include "lib/crc32.h"

#include "greatest.h"

#include <stddef.h>

static const uint8_t crc32_test_check[] = "123456789";

TEST crc32_test_check_value(
    void)
{
    ASSERT_EQ_FMT(0xcbf43926u, crc32_update(0, crc32_test_check, 9), "0x%08x");
    PASS();
}

TEST crc32_test_empty(
    void)
{
    ASSERT_EQ_FMT(0x00000000u, crc32_update(0, NULL, 0), "0x%08x");
    PASS();
}

TEST crc32_test_pieces(
    void)
{
    uint32_t crc;

    /* 1, 0, 3 and 5 bytes */
    crc = crc32_update(0, crc32_test_check, 1);
    crc = crc32_update(crc, &crc32_test_check[1], 0);
    crc = crc32_update(crc, &crc32_test_check[1], 3);
    crc = crc32_update(crc, &crc32_test_check[4], 5);
    ASSERT_EQ_FMT(0xcbf43926u, crc, "0x%08x");
    PASS();
}

TEST crc32_test_zeros(
    void)
{
    static const uint8_t zeros[32] = {0};

    /* zlib.crc32(bytes(32)) */
    ASSERT_EQ_FMT(0x190a55adu, crc32_update(0, zeros, sizeof(zeros)), "0x%08x");
    PASS();
}

SUITE(crc32_iso_hdlc)
{
    RUN_TEST(crc32_test_check_value);
    RUN_TEST(crc32_test_empty);
    RUN_TEST(crc32_test_pieces);
    RUN_TEST(crc32_test_zeros);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(crc32_iso_hdlc);
    GREATEST_MAIN_END();
}
