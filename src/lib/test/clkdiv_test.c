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

#include "lib/clkdiv.h"

#include "greatest.h"

#include <stdlib.h>

/* The ranges of the timers and PWM units, with the 100 ticks that sch_timer asks for */
static const clkdiv_range_t clkdiv_test_stm32 = {1, 65536, 100, 65535};
/* The divider is in 1/16, so the clock is 16 times that of the chip */
static const clkdiv_range_t clkdiv_test_rp2350 = {16, 4096, 100, 65535};
/* The driver tries one divider at a time */
static const clkdiv_range_t clkdiv_test_nrf52_div2 = {2, 2, 100, 32767};

typedef struct {
    const clkdiv_range_t *range;
    uint32_t clock_hz;
    uint32_t frequency;
    uint32_t divider;
    uint32_t period_ticks;
    uint32_t rate_centihz;
} clkdiv_test_case_t;

/* By hand: rate = clock / divider / period */
TEST clkdiv_test_schedules(
    void)
{
    static const clkdiv_test_case_t cases[] = {
        /* F7: 216000000 / 50 = 4320000 = 72 * 60000 */
        {&clkdiv_test_stm32, 216000000, 50, 72, 60000, 5000},
        {&clkdiv_test_stm32, 216000000, 1000, 4, 54000, 100000},
        {&clkdiv_test_stm32, 216000000, 8000, 1, 27000, 800000},
        /* 216000000 / 7000 = 30857.14 */
        {&clkdiv_test_stm32, 216000000, 7000, 1, 30857, 700003},
        {&clkdiv_test_stm32, 216000000, 16000, 1, 13500, 1600000},
        {&clkdiv_test_stm32, 216000000, 32000, 1, 6750, 3200000},
        /* F405, APB1 */
        {&clkdiv_test_stm32, 84000000, 8000, 1, 10500, 800000},
        /* RP2350 at 150 MHz: 2400000 = 40 * 60000 and 240000000 = 3750 * 64000 */
        {&clkdiv_test_rp2350, 2400000000, 1000, 40, 60000, 100000},
        {&clkdiv_test_rp2350, 2400000000, 10, 3750, 64000, 1000},
        {&clkdiv_test_nrf52_div2, 16000000, 300, 2, 26667, 30000},
    };
    unsigned int i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const clkdiv_test_case_t *c = &cases[i];
        clkdiv_t found = {0};

        ASSERT(clkdiv_find(c->clock_hz, c->frequency, c->range, &found));
        ASSERT_EQ_FMT(c->divider, found.divider, "%u");
        ASSERT_EQ_FMT(c->period_ticks, found.period_ticks, "%u");
        ASSERT(clkdiv_is_in_range(&found, c->range));
        ASSERT_EQ_FMT(c->rate_centihz, (uint32_t) clkdiv_rate_centihz(c->clock_hz, &found), "%u");
    }
    PASS();
}

static uint32_t clkdiv_test_distance(
    const clkdiv_t *c,
    uint32_t wanted)
{
    uint32_t product = c->divider * c->period_ticks;

    return product > wanted ? product - wanted : wanted - product;
}

/* An exact rate gives the same float as 1/frequency; 30857 ticks of 216 MHz are not 1/7000 s */
TEST clkdiv_test_period(
    void)
{
    ASSERT_EQ(1.0f / 1000.0f, clkdiv_period_sec(216000000, &(const clkdiv_t) {4, 54000}));
    ASSERT_EQ(1.0f / 10.0f, clkdiv_period_sec(2400000000, &(const clkdiv_t) {3750, 64000}));
    ASSERT_IN_RANGE(142.8564815e-6f, clkdiv_period_sec(216000000, &(const clkdiv_t) {1, 30857}), 2e-11f);
    /* A product above 32 bits */
    ASSERT_IN_RANGE(19.8841077f, clkdiv_period_sec(216000000, &(const clkdiv_t) {65536, 65536}), 2e-6f);
    PASS();
}

/* Nothing in a small range is closer, and nothing as close has a smaller divider */
TEST clkdiv_test_closest(
    void)
{
    static const clkdiv_range_t range = {3, 40, 5, 50};
    uint32_t wanted;

    for (wanted = 1; wanted <= 2100; wanted++) {
        uint32_t closest = UINT32_MAX;
        clkdiv_t best = {0};
        clkdiv_t found = {0};
        clkdiv_t c;

        for (c.divider = range.divider_min; c.divider <= range.divider_max; c.divider++) {
            for (c.period_ticks = range.period_ticks_min; c.period_ticks <= range.period_ticks_max; c.period_ticks++) {
                uint32_t error = clkdiv_test_distance(&c, wanted);
                if (error < closest) {
                    closest = error;
                    best = c;
                }
            }
        }
        /* Outside of the products that the range has, the search may refuse, but does not give a worse one */
        if (wanted >= range.divider_min * range.period_ticks_min &&
            wanted <= range.divider_max * range.period_ticks_max) {
            ASSERT(clkdiv_find(wanted, 1, &range, &found));
            ASSERT_EQ_FMT(best.divider, found.divider, "%u");
            ASSERT_EQ_FMT(closest, clkdiv_test_distance(&found, wanted), "%u");
        } else if (clkdiv_find(wanted, 1, &range, &found)) {
            ASSERT_EQ_FMT(closest, clkdiv_test_distance(&found, wanted), "%u");
        }
    }
    PASS();
}

/* 100 ticks per period keep the rate within 0.5 % */
TEST clkdiv_test_error(
    void)
{
    static const uint32_t clocks[] = {84000000, 90000000, 96000000, 168000000, 180000000, 216000000};
    unsigned int i;
    uint32_t frequency;

    for (i = 0; i < sizeof(clocks) / sizeof(clocks[0]); i++) {
        for (frequency = 1; frequency <= 80000; frequency += 1 + frequency / 100) {
            clkdiv_t found = {0};
            int64_t rate;

            ASSERT(clkdiv_find(clocks[i], frequency, &clkdiv_test_stm32, &found));
            rate = (int64_t) clkdiv_rate_centihz(clocks[i], &found);
            ASSERT(200 * llabs(rate - 100 * (int64_t) frequency) <= 100 * (int64_t) frequency);
        }
    }
    PASS();
}

TEST clkdiv_test_limits(
    void)
{
    clkdiv_t found = {0};

    /* 150 MHz / 256 / 65535 is 8.94 Hz */
    ASSERT(clkdiv_find(2400000000, 9, &clkdiv_test_rp2350, &found));
    ASSERT_FALSE(clkdiv_find(2400000000, 8, &clkdiv_test_rp2350, &found));
    /* 216 MHz / 100 */
    ASSERT(clkdiv_find(216000000, 2160000, &clkdiv_test_stm32, &found));
    ASSERT_FALSE(clkdiv_find(216000000, 2200000, &clkdiv_test_stm32, &found));
    ASSERT_FALSE(clkdiv_find(216000000, UINT32_MAX, &clkdiv_test_stm32, &found));
    ASSERT_FALSE(clkdiv_find(216000000, 0, &clkdiv_test_stm32, &found));
    /* The products pass 32 bits */
    ASSERT_EQ_FMT(UINT32_C(5), (uint32_t) clkdiv_rate_centihz(216000000, &(const clkdiv_t) {65536, 65536}), "%u");

    ASSERT(clkdiv_is_in_range(&(const clkdiv_t) {1, 100}, &clkdiv_test_stm32));
    ASSERT(clkdiv_is_in_range(&(const clkdiv_t) {65536, 65535}, &clkdiv_test_stm32));
    ASSERT_FALSE(clkdiv_is_in_range(&(const clkdiv_t) {0, 100}, &clkdiv_test_stm32));
    ASSERT_FALSE(clkdiv_is_in_range(&(const clkdiv_t) {65537, 100}, &clkdiv_test_stm32));
    ASSERT_FALSE(clkdiv_is_in_range(&(const clkdiv_t) {1, 99}, &clkdiv_test_stm32));
    ASSERT_FALSE(clkdiv_is_in_range(&(const clkdiv_t) {1, 65536}, &clkdiv_test_stm32));
    PASS();
}

SUITE(clkdiv)
{
    RUN_TEST(clkdiv_test_schedules);
    RUN_TEST(clkdiv_test_period);
    RUN_TEST(clkdiv_test_closest);
    RUN_TEST(clkdiv_test_error);
    RUN_TEST(clkdiv_test_limits);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(clkdiv);
    GREATEST_MAIN_END();
}
