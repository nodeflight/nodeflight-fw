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
 * test_timer - runs calls on a timer output and on pins for the scripts tools/board/timer_*_tests.py
 *
 * A wire leads from the output to the input. One run sets up the output, makes the calls of its action, and measures
 * the input. The script sets the parameters of the run and then its number, which starts it. A driver can keep the
 * first mode of an output until a restart, so the output is set up in a run, not in the load, and only once.
 *
 * The input is measured in one of two ways. An interrupt at each edge starts a task, which takes the time of the edge
 * from edge_time.h: for edges that are 15 us apart or more. For faster bursts, edge_capture.h takes the times that the
 * hardware has stored, with interrupts off.
 *
 *   mod <name> test_timer <pwm> <input> <pin> <schedule> <run> <action> <mode> <rate> <pulses> <width> <width2> \
 *       <pattern> <tolerance> <edge> <time>
 */

#include "core/config.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/log.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "integration/rtos_time.h"
#include "target/driver_test/burst_setup.h"
#include "target/driver_test/call_time.h"
#include "target/driver_test/edge_capture.h"
#include "target/driver_test/edge_time.h"
#include "target/driver_test/pulse_check.h"
#include "target/driver_test/test_timer_md.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Not in integration/sys_allocation.h, which has the tasks of the firmware. The task of the edges is above all others:
 * its delay is an error of the measurement, or loses an edge where the hardware stores the time */
#define SYS_ALLOCATION_MD_TEST_TIMER      "test_timer", 256, 7
#define SYS_ALLOCATION_MD_TEST_TIMER_EDGE "test_edge", 256, SYS_ALLOCATION_SENSOR_PRIORITY

/* Time between two looks at the number of the run */
#define TEST_TIMER_POLL_MS 10

#define TEST_TIMER_NOTIFY_EDGE 0x1

#define TEST_TIMER_EDGES_MAX  2048
#define TEST_TIMER_PULSES_MAX 32

/* Ticks of a period, for a resolution of the width of 0.1 % */
#define TEST_TIMER_PERIOD_TICKS_MIN 1000

/* Longest time with interrupts off, from the start of the burst */
#define TEST_TIMER_CAPTURE_US 60

/* The pulse that TEST_TIMER_ACTION_BURST_WRONG changes */
#define TEST_TIMER_WRONG_PULSE 5

#define TEST_TIMER_CALLS 1000

/* The width of the parameter width that makes no call */
#define TEST_TIMER_WIDTH_NONE -1

typedef enum test_timer_action_e {
    /* Levels: the input with pull-up, and with pull-down. The output is not set up */
    TEST_TIMER_ACTION_PULL = 0,
    /* Levels: the pin set high before its setup, then low, then high. The output is not set up */
    TEST_TIMER_ACTION_PIN,
    /* Levels: the input at the end */
    TEST_TIMER_ACTION_CYCLIC,
    TEST_TIMER_ACTION_CHANGES,
    /* Levels: the input before hold_low(), right after it, and at the end */
    TEST_TIMER_ACTION_HOLD,
    /* Levels: the input at the end */
    TEST_TIMER_ACTION_BURST,
    TEST_TIMER_ACTION_BURST_CAPTURE,
    TEST_TIMER_ACTION_LONGEST,
    /* Stores the setup of a burst for the next start. The output is not set up */
    TEST_TIMER_ACTION_STORE,
    /* As TEST_TIMER_ACTION_BURST_CAPTURE, with one pulse in the middle between both widths: the measurement has to find
     * it */
    TEST_TIMER_ACTION_BURST_WRONG
} test_timer_action_t;

/* The bits of the output refused */
#define TEST_TIMER_REFUSED_SEND        0x1 /* The first send() */
#define TEST_TIMER_REFUSED_SECOND_SEND 0x2 /* A send() during the burst */
#define TEST_TIMER_REFUSED_RECEIVE     0x4 /* A receive() during the burst */

typedef struct test_timer_s {
    if_pwm_handle_t pwm;
    if_gpio_handle_t input;
    if_gpio_handle_t pin;
    sc_handle_t schedule;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(TEST_TIMER) task_stack;
    rtos_task_t *edge_task;
    RTOS_TASK_STACK_MODULE(TEST_TIMER_EDGE) edge_task_stack;

    const int32_t *run;
    const int32_t *action;
    const int32_t *mode;
    const int32_t *rate;
    const int32_t *pulses;
    const int32_t *width;
    const int32_t *width2;
    const int32_t *pattern;
    const int32_t *tolerance;
    const int32_t *edge;
    const int32_t *time;

    /* Outputs */
    int32_t done;
    int32_t status;
    int32_t period_ticks;
    int32_t period_ns;
    int32_t levels;
    int32_t edges;
    int32_t rises;
    int32_t pulses_seen;
    int32_t first;
    int32_t second;
    int32_t other;
    int32_t bits;
    int32_t period_min_ns;
    int32_t period_max_ns;
    int32_t period_mean_ns;
    int32_t refused;
    int32_t received;
    int32_t longest_us;
    int32_t lost;
    int32_t width_error_ns;

    bool configured;
    uint32_t widths[TEST_TIMER_PULSES_MAX];

    /* The edge task writes the record while it is open */
    volatile bool recording;
    /* A pulse is low */
    bool inverted;
    volatile int32_t record_count;
    pulse_check_edge_t *record;
} test_timer_t;

static void test_timer_task(void *storage);

static void test_timer_edge_task(void *storage);

static int test_timer_configure_burst(
    test_timer_t *test,
    const burst_setup_t *setup);

MD_STORAGE(test_timer, test_timer_t);

int test_timer_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_timer_t *test = storage;
    sc_t *sched = args[TEST_TIMER_ARG_SCHEDULE].sched;
    burst_setup_t setup;

    test->pwm = IF_PWM(args[TEST_TIMER_ARG_PWM].iface);
    test->input = IF_GPIO(args[TEST_TIMER_ARG_INPUT].iface);
    test->pin = IF_GPIO(args[TEST_TIMER_ARG_PIN].iface);
    test->schedule = sc_get_handle(sched);
    if (sc_configure_source(sched, 1.0f / TEST_TIMER_RATE_SCHEDULE) != 0) {
        return -1;
    }
    if (rtos_alloc_stage((void **) &test->record, TEST_TIMER_EDGES_MAX * sizeof(pulse_check_edge_t)) < 0) {
        return -1;
    }
    if (lk_register(
            md,
            name,
            &test->done,
            &test->status,
            &test->period_ticks,
            &test->period_ns,
            &test->levels,
            &test->edges,
            &test->rises,
            &test->pulses_seen,
            &test->first,
            &test->second,
            &test->other,
            &test->bits,
            &test->period_min_ns,
            &test->period_max_ns,
            &test->period_mean_ns,
            &test->refused,
            &test->received,
            &test->longest_us,
            &test->lost,
            &test->width_error_ns) < 0) {
        return -1;
    }
    if (lk_request(args[TEST_TIMER_ARG_RUN].name, LK_TYPE_INT, (const void **) &test->run) < 0 ||
        lk_request(args[TEST_TIMER_ARG_ACTION].name, LK_TYPE_INT, (const void **) &test->action) < 0 ||
        lk_request(args[TEST_TIMER_ARG_MODE].name, LK_TYPE_INT, (const void **) &test->mode) < 0 ||
        lk_request(args[TEST_TIMER_ARG_RATE].name, LK_TYPE_INT, (const void **) &test->rate) < 0 ||
        lk_request(args[TEST_TIMER_ARG_PULSES].name, LK_TYPE_INT, (const void **) &test->pulses) < 0 ||
        lk_request(args[TEST_TIMER_ARG_WIDTH].name, LK_TYPE_INT, (const void **) &test->width) < 0 ||
        lk_request(args[TEST_TIMER_ARG_WIDTH2].name, LK_TYPE_INT, (const void **) &test->width2) < 0 ||
        lk_request(args[TEST_TIMER_ARG_PATTERN].name, LK_TYPE_INT, (const void **) &test->pattern) < 0 ||
        lk_request(args[TEST_TIMER_ARG_TOLERANCE].name, LK_TYPE_INT, (const void **) &test->tolerance) < 0 ||
        lk_request(args[TEST_TIMER_ARG_EDGE].name, LK_TYPE_INT, (const void **) &test->edge) < 0 ||
        lk_request(args[TEST_TIMER_ARG_TIME].name, LK_TYPE_INT, (const void **) &test->time) < 0) {
        return -1;
    }
    if (burst_setup_take(&setup) && test_timer_configure_burst(test, &setup) != 0) {
        cf_error("Cannot set up burst");
        return -1;
    }
    if (RTOS_TASK_MODULE(TEST_TIMER_EDGE, name, &test->edge_task, &test->edge_task_stack, test_timer_edge_task, test) <
        0) {
        return -1;
    }
    return RTOS_TASK_MODULE(TEST_TIMER, name, &test->task, &test->task_stack, test_timer_task, test);
}

static void test_timer_edge_task(
    void *storage)
{
    test_timer_t *test = storage;
    uint32_t time_us;
    bool level;

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, TEST_TIMER_NOTIFY_EDGE, NULL, RTOS_WAIT_FOREVER);
        time_us = edge_time_us();
        level = if_gpio_get_value(test->input);
        if (test->recording && test->record_count < TEST_TIMER_EDGES_MAX) {
            test->record[test->record_count] = (pulse_check_edge_t) {
                .time_ns = time_us * 1000,
                .active = level != test->inverted,
            };
            test->record_count++;
        }
    }
}

static uint32_t test_timer_ticks(
    const test_timer_t *test,
    int32_t permille)
{
    return (uint32_t) ((int64_t) test->period_ticks * permille / 1000);
}

static uint32_t test_timer_width_ns(
    const test_timer_t *test,
    int32_t permille)
{
    return permille < 0 ? 0 : (uint32_t) ((int64_t) test->period_ns * permille / 1000);
}

/* Waits for a number of periods, and up to two ticks more */
static void test_timer_wait_periods(
    const test_timer_t *test,
    int32_t periods)
{
    rtos_delay(rtos_ms_to_ticks((uint32_t) ((int64_t) test->period_ns * periods / 1000000)) + 2);
}

static burst_setup_t test_timer_get_setup(
    const test_timer_t *test)
{
    return (burst_setup_t) {
        .mode = (if_pwm_mode_t) *test->mode,
        .rate = (uint32_t) *test->rate,
        .pulses = (uint16_t) *test->pulses,
    };
}

static int test_timer_configure_burst(
    test_timer_t *test,
    const burst_setup_t *setup)
{
    const if_pwm_burst_cf_t burst = {
        .frequency_hz = setup->rate,
        .pulses_count = setup->pulses,
    };
    if_pwm_cf_t config = {.mode = setup->mode};

    if (setup->mode == PWM_MODE_BURST_CAPTURE) {
        config.u.burst_capture.burst = burst;
        config.u.burst_capture.widths_count = TEST_TIMER_PULSES_MAX;
    } else if (setup->mode == PWM_MODE_BURST) {
        config.u.burst = burst;
    } else {
        return -1;
    }
    if (if_pwm_configure(test->pwm, &config) != 0) {
        return -1;
    }
    test->configured = true;
    return 0;
}

static int test_timer_configure(
    test_timer_t *test)
{
    burst_setup_t setup = test_timer_get_setup(test);

    if (test->configured) {
        return 0;
    }
    if (setup.mode != PWM_MODE_CYCLIC) {
        /* Without a stored setup. Only a timer without bursts is asked here, and refuses */
        return test_timer_configure_burst(test, &setup);
    }
    if (if_pwm_configure(
            test->pwm,
            &(const if_pwm_cf_t) {
                .mode = PWM_MODE_CYCLIC,
                .u.cyclic =
                    {
                        .frequency_hz = setup.rate,
                        .period_ticks_min = TEST_TIMER_PERIOD_TICKS_MIN,
                    },
            }) != 0) {
        return -1;
    }
    test->configured = true;
    return 0;
}

static int test_timer_record_start(
    test_timer_t *test)
{
    test->record_count = 0;
    if (if_gpio_configure(
            test->input,
            &(const if_gpio_cf_t) {
                .mode = GPIO_MODE_IN_EDGE,
                .u.in_edge =
                    {
                        .pull = GPIO_PULL_NONE,
                        .edge = (if_gpio_edge_t) *test->edge,
                        .event = {.task = test->edge_task, .bits = TEST_TIMER_NOTIFY_EDGE},
                    },
            }) != 0) {
        return -1;
    }
    edge_time_start(test->input);
    test->recording = true;
    return 0;
}

/* Ends the record, and sets the outputs of its edges */
static void test_timer_record_stop(
    test_timer_t *test)
{
    const pulse_check_widths_t widths = {
        .first_ns = test_timer_width_ns(test, *test->width),
        .second_ns = test_timer_width_ns(test, *test->width2),
        .tolerance_ns = (uint32_t) *test->tolerance,
    };
    pulse_check_result_t result;
    int32_t i;

    test->recording = false;
    pulse_check_compare(test->record, test->record_count, &widths, &result);
    test->edges = test->record_count;
    for (i = 0; i < test->record_count; i++) {
        test->rises += test->record[i].active != test->inverted;
    }
    test->pulses_seen = result.pulses;
    test->first = result.first;
    test->second = result.second;
    test->other = result.other;
    test->bits = (int32_t) result.bits;
    test->period_min_ns = (int32_t) result.period_min_ns;
    test->period_max_ns = (int32_t) result.period_max_ns;
    test->period_mean_ns = (int32_t) result.period_mean_ns;
    test->width_error_ns = (int32_t) result.width_error_ns;
}

static void test_timer_add_level(
    test_timer_t *test,
    int bit)
{
    test->levels |= (int32_t) if_gpio_get_value(test->input) << bit;
}

static int test_timer_configure_input(
    test_timer_t *test,
    if_gpio_pull_t pull)
{
    return if_gpio_configure(test->input, &(const if_gpio_cf_t) {.mode = GPIO_MODE_IN, .u.in = {.pull = pull}});
}

static void test_timer_pull(
    test_timer_t *test)
{
    test->status = test_timer_configure_input(test, GPIO_PULL_UP);
    rtos_delay(2);
    test_timer_add_level(test, 0);
    test->status |= test_timer_configure_input(test, GPIO_PULL_DOWN);
    rtos_delay(2);
    test_timer_add_level(test, 1);
}

static void test_timer_longest(
    test_timer_t *test,
    const call_time_t *call)
{
    int32_t time = call_time_end(call);

    if (time > test->longest_us) {
        test->longest_us = time;
    }
}

static void test_timer_pin(
    test_timer_t *test)
{
    call_time_t call;
    int i;

    if_gpio_set_value(test->pin, true);
    test->status = if_gpio_configure(test->pin, &(const if_gpio_cf_t) {.mode = GPIO_MODE_OUT});
    for (i = 0; i < 3; i++) {
        if (i > 0) {
            if_gpio_set_value(test->pin, i == 2);
            /* The line has to follow, and some chips read it through a synchronizer */
            rtos_busy_wait_us(2);
        }
        test->levels |= (int32_t) if_gpio_get_value(test->pin) << i;
    }
    for (i = 0; i < TEST_TIMER_CALLS; i++) {
        call = call_time_start();
        if_gpio_set_value(test->pin, i % 2 != 0);
        test_timer_longest(test, &call);
        call = call_time_start();
        (void) if_gpio_get_value(test->pin);
        test_timer_longest(test, &call);
    }
}

static void test_timer_cyclic(
    test_timer_t *test)
{
    if (*test->width != TEST_TIMER_WIDTH_NONE) {
        if_pwm_set_width(test->pwm, test_timer_ticks(test, *test->width));
        /* The pulses have the width after two periods */
        test_timer_wait_periods(test, 2);
    }
    test->status = test_timer_record_start(test);
    rtos_delay(rtos_ms_to_ticks((uint32_t) *test->time));
    test_timer_add_level(test, 0);
    test_timer_record_stop(test);
}

/* Changes the width at times that have no relation to the period */
static void test_timer_changes(
    test_timer_t *test)
{
    uint32_t period_us = (uint32_t) test->period_ns / 1000;
    int32_t i;

    if_pwm_set_width(test->pwm, test_timer_ticks(test, *test->width));
    test_timer_wait_periods(test, 2);
    test->status = test_timer_record_start(test);
    for (i = 1; i <= *test->pulses; i++) {
        if_pwm_set_width(test->pwm, test_timer_ticks(test, i % 2 != 0 ? *test->width2 : *test->width));
        /* Other tasks run in the delay */
        rtos_delay(1);
        rtos_busy_wait_us((uint32_t) i * 377 % period_us);
    }
    test_timer_record_stop(test);
}

static void test_timer_hold(
    test_timer_t *test)
{
    if_pwm_t *pwm = if_pwm_get(test->pwm);

    if_pwm_set_width(test->pwm, (uint32_t) test->period_ticks);
    test->status = test_timer_configure_input(test, GPIO_PULL_NONE);
    test_timer_wait_periods(test, 3);
    test_timer_add_level(test, 0);
    /* As in a fault handler, which has interrupts masked */
    rtos_critical_enter();
    pwm->hold_low(pwm);
    rtos_busy_wait_us(2);
    test_timer_add_level(test, 1);
    rtos_critical_exit();

    test->status |= test_timer_record_start(test);
    if_pwm_set_width(test->pwm, test_timer_ticks(test, *test->width));
    rtos_delay(rtos_ms_to_ticks((uint32_t) *test->time));
    test_timer_add_level(test, 2);
    test_timer_record_stop(test);
}

static void test_timer_send(
    test_timer_t *test)
{
    if (if_pwm_send(test->pwm, test->widths, (uint16_t) *test->pulses) != 0) {
        test->refused |= TEST_TIMER_REFUSED_SEND;
    }
}

/* Makes the calls that have to fail while a burst runs */
static void test_timer_send_during_burst(
    test_timer_t *test)
{
    uint32_t received[TEST_TIMER_PULSES_MAX];

    if (if_pwm_send(test->pwm, test->widths, (uint16_t) *test->pulses) != 0) {
        test->refused |= TEST_TIMER_REFUSED_SECOND_SEND;
    }
    if (*test->mode == PWM_MODE_BURST_CAPTURE && if_pwm_receive(test->pwm, received, TEST_TIMER_PULSES_MAX) < 0) {
        test->refused |= TEST_TIMER_REFUSED_RECEIVE;
    }
}

/* Sends a burst and takes the times of its edges from the hardware */
static void test_timer_capture(
    test_timer_t *test)
{
    edge_capture_result_t result = {.count = 0, .lost = true};

    rtos_critical_enter();
    /* A line that is not idle would swap the pulses and the gaps */
    test->status = if_gpio_get_value(test->input) == test->inverted ? edge_capture_start(test->input) : -1;
    if (test->status == 0) {
        test_timer_send(test);
        result = edge_capture_take(test->record, TEST_TIMER_EDGES_MAX, TEST_TIMER_CAPTURE_US);
    }
    rtos_critical_exit();

    test->lost = result.lost;
    test->record_count = result.count;
    test_timer_record_stop(test);
}

static void test_timer_burst(
    test_timer_t *test,
    bool capture)
{
    uint32_t received[TEST_TIMER_PULSES_MAX];

    if (capture) {
        test->status = test_timer_configure_input(test, GPIO_PULL_NONE);
        if (test->status != 0) {
            return;
        }
        /* The idle level of the first setup */
        rtos_delay(2);
        test_timer_capture(test);
    } else {
        rtos_delay(2);
        test->status = test_timer_record_start(test);
        test_timer_send(test);
        test_timer_send_during_burst(test);
        rtos_delay(rtos_ms_to_ticks((uint32_t) *test->time));
        test_timer_record_stop(test);
    }
    test_timer_wait_periods(test, *test->pulses);
    test_timer_add_level(test, 0);
    if (*test->mode == PWM_MODE_BURST_CAPTURE) {
        test->received = if_pwm_receive(test->pwm, received, TEST_TIMER_PULSES_MAX);
    }
}

static void test_timer_calls(
    test_timer_t *test)
{
    uint32_t received[TEST_TIMER_PULSES_MAX];
    call_time_t call;
    int i;

    for (i = 0; i < TEST_TIMER_CALLS; i++) {
        call = call_time_start();
        if (*test->mode == PWM_MODE_CYCLIC) {
            if_pwm_set_width(test->pwm, test->widths[i % 2]);
        } else if (if_pwm_send(test->pwm, test->widths, (uint16_t) *test->pulses) != 0) {
            test->refused |= TEST_TIMER_REFUSED_SEND;
        }
        test_timer_longest(test, &call);
        test_timer_wait_periods(test, *test->pulses);
        if (*test->mode == PWM_MODE_BURST_CAPTURE) {
            call = call_time_start();
            (void) if_pwm_receive(test->pwm, received, TEST_TIMER_PULSES_MAX);
            test_timer_longest(test, &call);
        }
    }
}

static void test_timer_clear(
    test_timer_t *test)
{
    test->status = 0;
    test->period_ticks = 0;
    test->period_ns = 0;
    test->levels = 0;
    test->edges = 0;
    test->rises = 0;
    test->pulses_seen = 0;
    test->first = 0;
    test->second = 0;
    test->other = 0;
    test->bits = 0;
    test->period_min_ns = 0;
    test->period_max_ns = 0;
    test->period_mean_ns = 0;
    test->refused = 0;
    test->received = 0;
    test->longest_us = 0;
    test->lost = 0;
    test->width_error_ns = 0;
}

static void test_timer_run(
    test_timer_t *test)
{
    test_timer_action_t action = (test_timer_action_t) *test->action;
    burst_setup_t setup;
    int i;

    test_timer_clear(test);
    if (action == TEST_TIMER_ACTION_PULL) {
        test_timer_pull(test);
        return;
    }
    if (action == TEST_TIMER_ACTION_PIN) {
        test_timer_pin(test);
        return;
    }
    if (action == TEST_TIMER_ACTION_STORE) {
        setup = test_timer_get_setup(test);
        test->status = burst_setup_store(&setup);
        return;
    }

    test->status = test_timer_configure(test);
    if (test->status != 0) {
        return;
    }
    test->period_ticks = (int32_t) if_pwm_get_period_ticks(test->pwm);
    test->period_ns = (int32_t) (if_pwm_get_period_sec(test->pwm) * 1e9f + 0.5f);
    test->inverted = *test->mode == PWM_MODE_BURST_CAPTURE;
    for (i = 0; i < TEST_TIMER_PULSES_MAX; i++) {
        bool second = ((uint32_t) *test->pattern >> i & 1) != 0;

        test->widths[i] = test_timer_ticks(test, second ? *test->width2 : *test->width);
    }

    if (action == TEST_TIMER_ACTION_BURST_WRONG) {
        /* Rounded up, as the ticks of both widths are rounded down */
        test->widths[TEST_TIMER_WRONG_PULSE] = (test_timer_ticks(test, *test->width) +
                                                test_timer_ticks(test, *test->width2) + 1) /
                                               2;
    }

    switch (action) {
    case TEST_TIMER_ACTION_PULL:
    case TEST_TIMER_ACTION_PIN:
    case TEST_TIMER_ACTION_STORE:
        break;
    case TEST_TIMER_ACTION_CYCLIC:
        test_timer_cyclic(test);
        break;
    case TEST_TIMER_ACTION_CHANGES:
        test_timer_changes(test);
        break;
    case TEST_TIMER_ACTION_HOLD:
        test_timer_hold(test);
        break;
    case TEST_TIMER_ACTION_BURST:
        test_timer_burst(test, false);
        break;
    case TEST_TIMER_ACTION_BURST_CAPTURE:
    case TEST_TIMER_ACTION_BURST_WRONG:
        test_timer_burst(test, true);
        break;
    case TEST_TIMER_ACTION_LONGEST:
        test_timer_calls(test);
        break;
    }
}

static void test_timer_task(
    void *storage)
{
    test_timer_t *test = storage;
    int32_t run;

    for (;;) {
        run = *test->run;
        if (run != test->done) {
            test_timer_run(test);
            /* Shows the script that it reads the log, which may be empty else */
            log_println("[test timer]: Run %ld", (long) run);
            test->done = run;
        }
        /* Only here: a monitor of the schedule sees no output that changes */
        sc_trigger_handle(test->schedule);
        rtos_delay(rtos_ms_to_ticks(TEST_TIMER_POLL_MS));
    }
}
