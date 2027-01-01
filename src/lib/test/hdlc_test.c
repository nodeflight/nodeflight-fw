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
 * Checks the bounds of lib/hdlc.c, which changes a frame in place. src/common/receiver/test/fport_test.c checks the
 * frames themselves.
 */

#include "lib/hdlc.h"

#include "greatest.h"
#include "lib/test/test_guard.h"

#define HDLC_TEST_SIZE 8

/*
 * A frame grows to twice its size and a boundary, when each byte needs an escape, and shrinks to its size again
 *
 * @verifies nffwlib-fn-2@1
 */
TEST hdlc_test_bounds(
    void)
{
    static const uint8_t data[HDLC_TEST_SIZE] = {
        HDLC_FRAME_BOUNDARY,
        HDLC_ESCAPE_CHAR,
        HDLC_XON,
        HDLC_XOFF,
        HDLC_FRAME_BOUNDARY,
        HDLC_ESCAPE_CHAR,
        HDLC_XON,
        HDLC_XOFF,
    };
    TEST_GUARDED(uint8_t[2 * HDLC_TEST_SIZE + 1]) frame;

    TEST_GUARD_SET(frame);
    memcpy(frame.value, data, sizeof(data));
    ASSERT_EQ(sizeof(frame.value), hdlc_frame_stuff(frame.value, sizeof(data)));
    ASSERT_GUARD(frame);
    ASSERT_EQ(sizeof(data), hdlc_frame_unstuff(frame.value, sizeof(frame.value)));
    ASSERT_MEM_EQ(data, frame.value, sizeof(data));
    ASSERT_GUARD(frame);
    PASS();
}

SUITE(hdlc_suite)
{
    RUN_TEST(hdlc_test_bounds);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(hdlc_suite);
    GREATEST_MAIN_END();
}
