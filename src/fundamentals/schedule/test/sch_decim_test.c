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
 * Checks sch_decim through configurations: the period that it calculates, and that the load stops for a circle, a
 * schedule without a source, a second source and a factor below 1. The tests run in a task of the RTOS: sc_define()
 * creates a mutex and a task.
 */

#include "core/scheduler.h"
#include "core/identity.h"
#include "core/test/test_disk.h"

#include "integration/rtos.h"

#include "greatest.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/**
 * Through a configuration: the second sch_decim writes to a schedule that has its source, and the load stops there
 *
 * @verifies nffwplt-sch-2@1
 */
TEST sch_test_decim_refuses(
    void)
{
    static const char cfg[] = "begin t 0.1\n"
                              "sch src 0\n"
                              "sch tgt 1\n"
                              "mod - sch_decim src tgt 2\n"
                              "mod - sch_decim src tgt 2\n"
                              "end t\n";

    ASSERT_EQ(-1, test_disk_load(cfg, sizeof(cfg) - 1));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Sch tgt has source", identity_get_load_reason());
    PASS();
}

/**
 * A factor of the configuration must not reach the assert of sc_follow(). A factor of 1 is in sch_test_decim_period()
 *
 * @verifies nffwcom-dev-5@2
 */
TEST sch_test_decim_factor(
    int factor)
{
    char cfg[128];
    char reason[IDENTITY_REASON_SIZE];
    /* The schedules of the loads before stay, so each load has names of its own */
    int len = snprintf(
        cfg,
        sizeof(cfg),
        "begin t 0.1\nsch src%d 0\nsch tgt%d 1\nmod - sch_decim src%d tgt%d %d\nend t\n",
        factor,
        factor,
        factor,
        factor,
        factor);

    snprintf(reason, sizeof(reason), "Decimation %d, min 1", factor);
    ASSERT_EQ(-1, test_disk_load(cfg, len));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ(reason, identity_get_load_reason());
    PASS();
}

/**
 * Through two factors, across stages, and with each source on a later line than the schedules that follow it. A factor of
 * 1 gives the period itself
 *
 * @verifies nffwfun-div-1@1
 */
TEST sch_test_decim_period(
    void)
{
    static const char cfg[] = "begin p1 0.1\n"
                              "sch p_c 0\n"
                              "sch p_b 1\n"
                              "sch p_a 2\n"
                              "sch p_e 1\n"
                              "mod - sch_decim p_a p_e 1\n"
                              "mod - sch_decim p_b p_c 5\n"
                              "mod - sch_decim p_a p_b 4\n"
                              "mod - sch_manual p_a 8000\n"
                              "end p1\n"
                              "begin p2 0.1\n"
                              "sch p_d 0\n"
                              "mod - sch_decim p_c p_d 3\n"
                              "end p2\n";

    ASSERT_EQ(0, test_disk_load(cfg, sizeof(cfg) - 1));
    ASSERT_IN_RANGE(1.0f / 8000, sc_get_period(sc_get("p_a")), 1e-9f);
    ASSERT_EQ(sc_get_period(sc_get("p_a")), sc_get_period(sc_get("p_e")));
    ASSERT_IN_RANGE(4.0f / 8000, sc_get_period(sc_get("p_b")), 1e-9f);
    ASSERT_IN_RANGE(20.0f / 8000, sc_get_period(sc_get("p_c")), 1e-8f);
    ASSERT_IN_RANGE(60.0f / 8000, sc_get_period(sc_get("p_d")), 1e-8f);
    PASS();
}

/* No schedule of a circle would ever run. The load stops at the line that closes it */
TEST sch_test_decim_circle(
    void)
{
    static const char one[] = "begin c1 0.1\nsch c_a 0\nmod - sch_decim c_a c_a 2\nend c1\n";
    static const char three[] = "begin c2 0.1\nsch c_b 0\nsch c_c 0\nsch c_d 0\n"
                                "mod - sch_decim c_b c_c 2\nmod - sch_decim c_c c_d 2\n"
                                "mod - sch_decim c_d c_b 2\nend c2\n";

    ASSERT_EQ(-1, test_disk_load(one, sizeof(one) - 1));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Sch c_a follows itself", identity_get_load_reason());
    ASSERT_EQ(-1, test_disk_load(three, sizeof(three) - 1));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Sch c_b follows itself", identity_get_load_reason());
    /* Later loads start all schedules */
    ASSERT_EQ(0, sc_configure_source(sc_get("c_a"), 1.0f));
    ASSERT_EQ(0, sc_configure_source(sc_get("c_b"), 1.0f));
    PASS();
}

/* The schedule without a source is named, not the one that follows it */
TEST sch_test_decim_no_source(
    void)
{
    static const char cfg[] = "begin n1 0.1\nsch n_a 0\nsch n_b 0\nmod - sch_decim n_a n_b 2\nend n1\n";

    ASSERT_EQ(-1, test_disk_load(cfg, sizeof(cfg) - 1));
    ASSERT_STR_EQ("No period n_a", identity_get_load_reason());
    ASSERT_EQ(0.0f, sc_get_period(sc_get("n_b")));
    PASS();
}

SUITE(sch_source)
{
    /* Before the loads that leave schedules without a source */
    RUN_TEST(sch_test_decim_period);
    RUN_TEST(sch_test_decim_circle);
    RUN_TEST(sch_test_decim_no_source);
    RUN_TEST(sch_test_decim_refuses);
    RUN_TESTp(sch_test_decim_factor, 0);
    RUN_TESTp(sch_test_decim_factor, -1);
}

GREATEST_MAIN_DEFS();

static void sch_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(sch_source);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, sch_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
