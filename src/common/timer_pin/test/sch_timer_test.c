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
 * Checks that sch_timer_init() returns -1 when the target schedule already has a source, so that the load stops at
 * the line, and that it sets the period that the timer has. The test runs in a task of the RTOS: sc_define()
 * creates a mutex and a task.
 */

#include "core/scheduler.h"
#include "core/module.h"
#include "core/interface_types.h"
#include "core/identity.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "common/timer_pin/sch_timer_md.h"

#include "integration/rtos.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int sch_test_configure_calls;
static if_pwm_cf_t sch_test_configured;
/* The rates that the timer reaches, as clkdiv_find() of the drivers decides */
static uint32_t sch_test_rate_min = 1;
static uint32_t sch_test_rate_max = UINT32_MAX;

static int sch_test_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    sch_test_configure_calls++;
    sch_test_configured = *config;
    return (config->u.tick.frequency_hz >= sch_test_rate_min && config->u.tick.frequency_hz <= sch_test_rate_max) ? 0
                                                                                                                  : -1;
}

/* The timer of the test does not reach 100 Hz exactly */
#define SCH_TEST_PERIOD_SEC 0.01002f

static float sch_test_get_period_sec(
    const if_pwm_t *iface)
{
    return SCH_TEST_PERIOD_SEC;
}

/* @verifies nffwplt-sch-2@1 */
TEST sch_test_timer_refuses(
    void)
{
    sc_t *sched = sc_define("timer_sch", 2);
    if_pwm_t pwm = {.configure = sch_test_configure, .get_period_sec = sch_test_get_period_sec};
    md_arg_t args[3] = {0};

    args[SCH_TIMER_ARG_TIMER].iface = test_if_handle(&pwm.header, PP_PWM);
    args[SCH_TIMER_ARG_SCHEDULE].sched = sched;
    args[SCH_TIMER_ARG_FREQUENCY].const_int = 100;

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

/**
 * Rates at both ends of what the timer reaches, and beside them; 0 and a negative one
 *
 * @verifies nffwcom-dev-5@2
 */
TEST sch_test_timer_rates(
    void)
{
    static const struct {
        const char *sched;
        int32_t frequency;
        int result;
    } cases[] = {
        {"tr0", 0, -1},
        {"tr1", -1, -1},
        {"tr2", 15, -1},
        {"tr3", 16, 0},
        {"tr4", 32000, 0},
        {"tr5", 32001, -1},
        {"tr6", INT32_MAX, -1},
        {"tr7", INT32_MIN, -1},
    };
    if_pwm_t pwm = {.configure = sch_test_configure, .get_period_sec = sch_test_get_period_sec};
    md_arg_t args[3] = {0};
    unsigned int i;

    args[SCH_TIMER_ARG_TIMER].iface = test_if_handle(&pwm.header, PP_PWM);
    sch_test_rate_min = 16;
    sch_test_rate_max = 32000;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        args[SCH_TIMER_ARG_SCHEDULE].sched = sc_define(cases[i].sched, 2);
        ASSERT(args[SCH_TIMER_ARG_SCHEDULE].sched != NULL);
        args[SCH_TIMER_ARG_FREQUENCY].const_int = cases[i].frequency;
        ASSERT_EQ_FMT(cases[i].result, sch_timer_init(NULL, NULL, args, NULL), "%d");
    }
    PASS();
}

SUITE(sch_source)
{
    /* Before the loads that leave schedules without a source */
    RUN_TEST(sch_test_timer_refuses);
    RUN_TEST(sch_test_timer_rates);
}

GREATEST_MAIN_DEFS();

static void sch_test_task(
    void *storage)
{
    static const char cfg[] = "begin t 0.1\nend t\n";

    /* cf_error() needs the location of a load */
    if (!test_disk_start() || test_disk_load(cfg, sizeof(cfg) - 1) != 0) {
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
