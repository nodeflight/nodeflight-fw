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

#include "target/driver_test/pulse_check.h"

#include "greatest.h"

#define PULSE_CHECK_TEST_COUNT(_edges) ((int32_t) (sizeof(_edges) / sizeof((_edges)[0])))

static const pulse_check_widths_t pulse_check_test_widths = {.first_ns = 300, .second_ns = 600, .tolerance_ns = 20};

TEST pulse_check_widths_and_order(
    void)
{
    /* The clock wraps around in the second pulse */
    static const pulse_check_edge_t edges[] = {
        {UINT32_C(0xffffff00) - 1000, true},
        {UINT32_C(0xffffff00) - 700, false},
        {UINT32_C(0xffffff00), true},
        {590 - 256, false},
        {1010 - 256, true},
        {1310 - 256, false},
    };
    pulse_check_result_t result;

    pulse_check_compare(edges, PULSE_CHECK_TEST_COUNT(edges), &pulse_check_test_widths, &result);
    ASSERT_EQ(3, result.pulses);
    ASSERT_EQ(2, result.first);
    ASSERT_EQ(1, result.second);
    ASSERT_EQ(0, result.other);
    ASSERT_EQ(0x2, result.bits);
    ASSERT_EQ(1000, result.period_min_ns);
    ASSERT_EQ(1010, result.period_max_ns);
    ASSERT_EQ(1005, result.period_mean_ns);
    ASSERT_EQ(10, result.width_error_ns);
    PASS();
}

TEST pulse_check_cut_pulse(
    void)
{
    static const pulse_check_edge_t edges[] = {{0, true}, {279, false}, {1000, true}, {1321, false}};
    pulse_check_result_t result;

    pulse_check_compare(edges, PULSE_CHECK_TEST_COUNT(edges), &pulse_check_test_widths, &result);
    ASSERT_EQ(2, result.pulses);
    ASSERT_EQ(2, result.other);
    ASSERT_EQ(21, result.width_error_ns);
    PASS();
}

TEST pulse_check_lost_edge(
    void)
{
    /* The end of the first pulse is missing */
    static const pulse_check_edge_t edges[] = {{0, true}, {1000, true}, {1300, false}};
    pulse_check_result_t result;

    pulse_check_compare(edges, PULSE_CHECK_TEST_COUNT(edges), &pulse_check_test_widths, &result);
    ASSERT_EQ(1, result.pulses);
    ASSERT_EQ(1, result.first);
    ASSERT_EQ(1, result.other);
    PASS();
}

TEST pulse_check_partial_pulses(
    void)
{
    /* The record starts and ends in a pulse */
    static const pulse_check_edge_t edges[] = {{0, false}, {700, true}, {1000, false}, {1700, true}};
    pulse_check_result_t result;

    pulse_check_compare(edges, PULSE_CHECK_TEST_COUNT(edges), &pulse_check_test_widths, &result);
    ASSERT_EQ(1, result.pulses);
    ASSERT_EQ(1, result.first);
    ASSERT_EQ(0, result.other);
    ASSERT_EQ(1000, result.period_mean_ns);

    pulse_check_compare(edges, 0, &pulse_check_test_widths, &result);
    ASSERT_EQ(0, result.pulses);
    ASSERT_EQ(0, result.period_mean_ns);
    PASS();
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_TEST(pulse_check_widths_and_order);
    RUN_TEST(pulse_check_cut_pulse);
    RUN_TEST(pulse_check_lost_edge);
    RUN_TEST(pulse_check_partial_pulses);
    GREATEST_MAIN_END();
}
