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
 * Checks that sch_decim_init() and sch_timer_init() return -1 when the target schedule already has a source, so that
 * the load stops at the line. The tests run in a task of the RTOS: sc_define() creates a mutex and a task.
 * sch_timer sets the period that the timer has.
 */

#include "core/scheduler.h"
#include "core/module.h"
#include "core/interface_types.h"
#include "core/identity.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "module/scheduler/sch_timer_md.h"

#include "integration/rtos.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int sch_test_configure_calls;
static if_pwm_cf_t sch_test_configured;

static int sch_test_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    sch_test_configure_calls++;
    sch_test_configured = *config;
    return 0;
}

/* The timer of the test does not reach 100 Hz exactly */
#define SCH_TEST_PERIOD_SEC 0.01002f

static float sch_test_get_period_sec(
    const if_pwm_t *iface)
{
    return SCH_TEST_PERIOD_SEC;
}

/* Through a configuration: the second sch_decim writes to a schedule that has its source, and the load stops there */
TEST sch_test_decim_refuses(
    void)
{
    static const char cfg[] = "begin t 0.1\n"
                              "sch src 0\n"
                              "sch tgt 1\n"
                              "mod - sch_decim src tgt 2 100\n"
                              "mod - sch_decim src tgt 2 100\n"
                              "end t\n";

    ASSERT_EQ(-1, test_disk_load(cfg, sizeof(cfg) - 1));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Sch tgt has source", identity_get_load_reason());
    PASS();
}

/* A factor of the configuration must not reach the assert of sc_follow() */
TEST sch_test_decim_factor(
    int factor)
{
    char cfg[128];
    char reason[IDENTITY_REASON_SIZE];
    /* The schedules of the loads before stay, so each load has names of its own */
    int len = snprintf(
        cfg,
        sizeof(cfg),
        "begin t 0.1\nsch src%d 0\nsch tgt%d 1\nmod - sch_decim src%d tgt%d %d 100\nend t\n",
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

TEST sch_test_timer_refuses(
    void)
{
    sc_t *sched = sc_define("timer_sch", 2);
    if_pwm_t pwm = {.configure = sch_test_configure, .get_period_sec = sch_test_get_period_sec};
    md_arg_t args[3] = {0};

    args[SCH_TIMER_ARG_TIMER].iface = test_if_handle(&pwm.header, PP_PWM);
    args[SCH_TIMER_ARG_SCHEDULE].sched = sched;
    args[SCH_TIMER_ARG_FREQUENCY].const_int = 100;

    /* The location of cf_error() stays from the load of the first test */
    ASSERT_EQ(0, sch_timer_init(NULL, NULL, args, NULL));
    ASSERT_EQ(1, sch_test_configure_calls);
    ASSERT_EQ(PWM_MODE_TICK, sch_test_configured.mode);
    ASSERT_EQ(100, sch_test_configured.u.tick.frequency_hz);
    /* Not 1/frequency */
    ASSERT_EQ(SCH_TEST_PERIOD_SEC, sc_get_period(sched));
    ASSERT_EQ(sc_get_trigger(sched).task, sch_test_configured.u.tick.event.task);
    ASSERT_EQ(sc_get_trigger(sched).bits, sch_test_configured.u.tick.event.bits);
    ASSERT_EQ(-1, sch_timer_init(NULL, NULL, args, NULL));
    /* The timer is left alone when the schedule refuses */
    ASSERT_EQ(1, sch_test_configure_calls);
    PASS();
}

SUITE(sch_source)
{
    RUN_TEST(sch_test_decim_refuses);
    RUN_TESTp(sch_test_decim_factor, 0);
    RUN_TESTp(sch_test_decim_factor, -1);
    RUN_TEST(sch_test_timer_refuses);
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
