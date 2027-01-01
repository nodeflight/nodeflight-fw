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

#include "lib/serial_rx.h"

#include "greatest.h"
#include "lib/test/test_guard.h"

#include <string.h>

#define SERIAL_RX_TEST_SIZE 16
/* Several steps of a read, and a rest */
#define SERIAL_RX_TEST_LONG_SIZE 200

static const serial_rx_mode_t serial_rx_test_byte = {.wake = SERIAL_RX_WAKE_BYTE};
static const serial_rx_mode_t serial_rx_test_delimiter = {.wake = SERIAL_RX_WAKE_DELIMITER, .u.delimiter = '~'};
static const serial_rx_mode_t serial_rx_test_idle = {.wake = SERIAL_RX_WAKE_IDLE};

static uint8_t serial_rx_test_buf[SERIAL_RX_TEST_SIZE];

static void serial_rx_test_put(
    serial_rx_t *rx,
    const char *bytes)
{
    for (; *bytes != '\0'; bytes++) {
        serial_rx_put(rx, (uint8_t) *bytes);
    }
}

/* Every byte comes out once and in order, with each fill of the ring at each place in the buffer */
TEST serial_rx_test_order(
    void)
{
    serial_rx_t rx;
    uint8_t dst[SERIAL_RX_TEST_SIZE];
    uint8_t in = 0;
    uint8_t out = 0;
    int round;
    int count;
    int i;

    serial_rx_init(&rx, &serial_rx_test_idle, serial_rx_test_buf, SERIAL_RX_TEST_SIZE);
    for (round = 0; round < SERIAL_RX_TEST_SIZE; round++) {
        for (count = 0; count < SERIAL_RX_TEST_SIZE; count++) {
            ASSERT(serial_rx_is_empty(&rx));
            for (i = 0; i < count; i++) {
                serial_rx_put(&rx, in++);
            }
            ASSERT_EQ(count == 0, serial_rx_is_empty(&rx));
            ASSERT_EQ(count, serial_rx_get(&rx, dst, sizeof(dst)));
            for (i = 0; i < count; i++) {
                ASSERT_EQ(out++, dst[i]);
            }
        }
        /* Shifts the start of the next round by one place */
        serial_rx_put(&rx, in++);
        ASSERT_EQ(1, serial_rx_get(&rx, dst, sizeof(dst)));
        out++;
    }
    ASSERT_EQ(0, serial_rx_get(&rx, dst, sizeof(dst)));
    PASS();
}

/*
 * The ring and the reader keep to their buffers, from each place in the ring
 *
 * @verifies nffwlib-fn-2@1
 */
TEST serial_rx_test_bounds(
    void)
{
    TEST_GUARDED(uint8_t[SERIAL_RX_TEST_SIZE]) buf;
    TEST_GUARDED(uint8_t[5]) dst;
    serial_rx_t rx;
    int start;
    int i;

    TEST_GUARD_SET(buf);
    TEST_GUARD_SET(dst);
    serial_rx_init(&rx, &serial_rx_test_idle, buf.value, SERIAL_RX_TEST_SIZE);
    for (start = 0; start < SERIAL_RX_TEST_SIZE; start++) {
        /* More than the ring takes */
        for (i = 0; i < 2 * SERIAL_RX_TEST_SIZE; i++) {
            serial_rx_put(&rx, 0);
        }
        while (serial_rx_get(&rx, dst.value, sizeof(dst.value)) > 0) {
        }
        ASSERT_GUARD(buf);
        ASSERT_GUARD(dst);
    }
    PASS();
}

/* A full ring keeps what it has */
TEST serial_rx_test_full(
    void)
{
    serial_rx_t rx;
    uint8_t dst[2 * SERIAL_RX_TEST_SIZE];

    serial_rx_init(&rx, &serial_rx_test_idle, serial_rx_test_buf, SERIAL_RX_TEST_SIZE);
    serial_rx_test_put(&rx, "0123456789abcd");
    ASSERT_FALSE(serial_rx_is_full(&rx));
    serial_rx_test_put(&rx, "e");
    ASSERT(serial_rx_is_full(&rx));
    serial_rx_test_put(&rx, "fgh");
    ASSERT(serial_rx_is_full(&rx));
    ASSERT_EQ(15, serial_rx_get(&rx, dst, sizeof(dst)));
    ASSERT_MEM_EQ("0123456789abcde", dst, 15);
    ASSERT_FALSE(serial_rx_is_full(&rx));
    serial_rx_test_put(&rx, "xy");
    ASSERT_EQ(2, serial_rx_get(&rx, dst, sizeof(dst)));
    ASSERT_MEM_EQ("xy", dst, 2);
    PASS();
}

/* A read ends after a delimiter, or at the size of the caller */
TEST serial_rx_test_read_delimiter(
    void)
{
    serial_rx_t rx;
    uint8_t dst[SERIAL_RX_TEST_SIZE];

    serial_rx_init(&rx, &serial_rx_test_delimiter, serial_rx_test_buf, SERIAL_RX_TEST_SIZE);
    serial_rx_test_put(&rx, "abc~~de");
    ASSERT_EQ(2, serial_rx_get(&rx, dst, 2));
    ASSERT_MEM_EQ("ab", dst, 2);
    ASSERT_EQ(2, serial_rx_get(&rx, dst, sizeof(dst)));
    ASSERT_MEM_EQ("c~", dst, 2);
    ASSERT_EQ(1, serial_rx_get(&rx, dst, sizeof(dst)));
    ASSERT_EQ(2, serial_rx_get(&rx, dst, sizeof(dst)));
    ASSERT_MEM_EQ("de", dst, 2);

    /* The same byte is data in the other modes */
    serial_rx_init(&rx, &serial_rx_test_idle, serial_rx_test_buf, SERIAL_RX_TEST_SIZE);
    serial_rx_test_put(&rx, "a~b");
    ASSERT_EQ(3, serial_rx_get(&rx, dst, sizeof(dst)));
    PASS();
}

/* A read of several steps, from each place in the buffer, with the delimiter at each place or without one */
TEST serial_rx_test_long(
    void)
{
    static uint8_t buf[SERIAL_RX_TEST_LONG_SIZE];
    uint8_t dst[SERIAL_RX_TEST_LONG_SIZE];
    const int count = SERIAL_RX_TEST_LONG_SIZE - 1;
    serial_rx_t rx;
    int start;
    int delimiter;
    int expected;
    int i;

    for (start = 0; start < SERIAL_RX_TEST_LONG_SIZE; start++) {
        for (delimiter = 0; delimiter <= count; delimiter++) {
            serial_rx_init(&rx, &serial_rx_test_delimiter, buf, SERIAL_RX_TEST_LONG_SIZE);
            for (i = 0; i < start; i++) {
                serial_rx_put(&rx, 0);
                ASSERT_EQ(1, serial_rx_get(&rx, dst, 1));
            }
            for (i = 0; i < count; i++) {
                serial_rx_put(&rx, (i == delimiter) ? '~' : (uint8_t) (i | 0x80));
            }
            expected = (delimiter == count) ? count : delimiter + 1;
            memset(dst, 0, sizeof(dst));
            ASSERT_EQ(expected, serial_rx_get(&rx, dst, sizeof(dst)));
            for (i = 0; i < SERIAL_RX_TEST_LONG_SIZE; i++) {
                ASSERT_EQ((i >= expected) ? 0 : (i == delimiter) ? '~' : (uint8_t) (i | 0x80), dst[i]);
            }
            ASSERT_EQ(count - expected, serial_rx_get(&rx, dst, sizeof(dst)));
            ASSERT(serial_rx_is_empty(&rx));
        }
    }
    PASS();
}

/* Wakes by the mode; with less than 4 of 16 slots free, at every byte in every mode, also at dropped ones */
TEST serial_rx_test_wake(
    const serial_rx_mode_t *mode)
{
    serial_rx_t rx;
    uint8_t dst[SERIAL_RX_TEST_SIZE];
    int i;

    serial_rx_init(&rx, mode, serial_rx_test_buf, SERIAL_RX_TEST_SIZE);
    for (i = 1; i <= 20; i++) {
        bool delimiter = i % 5 == 0;
        bool expected = i > 12 || mode->wake == SERIAL_RX_WAKE_BYTE ||
                        (mode->wake == SERIAL_RX_WAKE_DELIMITER && delimiter);

        ASSERT_EQ(expected, serial_rx_put(&rx, delimiter ? '~' : 'a'));
    }
    while (serial_rx_get(&rx, dst, sizeof(dst)) > 0) {
    }
    ASSERT_EQ(mode->wake == SERIAL_RX_WAKE_BYTE, serial_rx_put(&rx, 'a'));
    PASS();
}

SUITE(serial_rx_test)
{
    RUN_TEST(serial_rx_test_order);
    RUN_TEST(serial_rx_test_bounds);
    RUN_TEST(serial_rx_test_full);
    RUN_TEST(serial_rx_test_read_delimiter);
    RUN_TEST(serial_rx_test_long);
    greatest_set_test_suffix("byte");
    RUN_TEST1(serial_rx_test_wake, &serial_rx_test_byte);
    greatest_set_test_suffix("delimiter");
    RUN_TEST1(serial_rx_test_wake, &serial_rx_test_delimiter);
    greatest_set_test_suffix("idle");
    RUN_TEST1(serial_rx_test_wake, &serial_rx_test_idle);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(serial_rx_test);
    GREATEST_MAIN_END();
}
