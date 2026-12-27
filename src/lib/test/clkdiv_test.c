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

/* Ticks per period of sch_timer */
#define PERIOD 1000

typedef struct {
    uint32_t clock_hz;
    uint32_t frequency;
    uint32_t divider;
    uint32_t rate_centihz;
} clkdiv_test_case_t;

/* By hand: rate = clock / divider / 1000 */
TEST clkdiv_test_schedules(
    void)
{
    static const clkdiv_test_case_t cases[] = {
        /* F7 */
        {216000000, 4, 54000, 400},
        {216000000, 50, 4320, 5000},
        {216000000, 1000, 216, 100000},
        {216000000, 3200, 68, 317647},
        {216000000, 6400, 34, 635294},
        {216000000, 7000, 31, 696774},
        {216000000, 8000, 27, 800000},
        {216000000, 16000, 14, 1542857},
        {216000000, 32000, 7, 3085714},
        /* F405, APB1 */
        {84000000, 8000, 11, 763636},
        {84000000, 32000, 3, 2800000},
        /* F446, APB2 and APB1 */
        {180000000, 8000, 23, 782609},
        {90000000, 7000, 13, 692308},
        /* F411 */
        {96000000, 7000, 14, 685714},
        {96000000, 32000, 3, 3200000},
    };
    unsigned int i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const clkdiv_test_case_t *c = &cases[i];
        uint32_t divider = 0;

        ASSERT(clkdiv_nearest(c->clock_hz, c->frequency * PERIOD, &divider));
        ASSERT_EQ_FMT(c->divider, divider, "%u");
        ASSERT_EQ_FMT(c->rate_centihz, (uint32_t) clkdiv_rate_centihz(c->clock_hz, divider, PERIOD), "%u");
    }
    PASS();
}

/* No divider is closer, for each rate of a schedule in Hz */
TEST clkdiv_test_nearest(
    void)
{
    static const uint32_t clocks[] = {84000000, 90000000, 96000000, 168000000, 180000000, 216000000};
    unsigned int i;
    uint32_t frequency;

    for (i = 0; i < sizeof(clocks) / sizeof(clocks[0]); i++) {
        for (frequency = 4; frequency <= 80000; frequency++) {
            uint32_t wanted = frequency * PERIOD;
            uint32_t divider = 0;
            int64_t error;

            ASSERT(clkdiv_nearest(clocks[i], wanted, &divider));
            error = (int64_t) divider * wanted - clocks[i];
            ASSERT(2 * error <= wanted && 2 * error >= -(int64_t) wanted);
        }
    }
    PASS();
}

TEST clkdiv_test_limits(
    void)
{
    uint32_t divider = 0;

    /* 216 MHz / 65536 is 3295.9 Hz */
    ASSERT(clkdiv_nearest(216000000, 3296, &divider));
    ASSERT_EQ_FMT(CLKDIV_MAX - 2, divider, "%u");
    ASSERT_FALSE(clkdiv_nearest(216000000, 3295, &divider));
    ASSERT_FALSE(clkdiv_nearest(216000000, 1, &divider));
    ASSERT_FALSE(clkdiv_nearest(216000000, 0, &divider));
    /* Above the clock */
    ASSERT(clkdiv_nearest(216000000, UINT32_MAX, &divider));
    ASSERT_EQ_FMT(UINT32_C(1), divider, "%u");
    /* The products pass 32 bits */
    ASSERT_EQ_FMT(UINT32_C(5), (uint32_t) clkdiv_rate_centihz(216000000, CLKDIV_MAX, 65536), "%u");
    PASS();
}

SUITE(clkdiv)
{
    RUN_TEST(clkdiv_test_schedules);
    RUN_TEST(clkdiv_test_nearest);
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
