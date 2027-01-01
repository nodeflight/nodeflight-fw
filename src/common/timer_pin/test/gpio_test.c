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
 * Runs the modules gpio_out and gpio_in on a pin in memory, which records the level at each change of its mode.
 */

#include "core/config.h"
#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "common/timer_pin/gpio_in_md.h"
#include "common/timer_pin/gpio_out_md.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GPIO_TEST_WAIT_TICKS 20

typedef struct gpio_test_pin_s {
    /* First, so the interface is the pin */
    if_gpio_t gpio;
    if_gpio_cf_t config;
    int configured;
    bool refuse;
    /* The level when the output was enabled */
    bool level_at_configure;
    bool level;
} gpio_test_pin_t;

static int gpio_test_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    gpio_test_pin_t *pin = (gpio_test_pin_t *) iface;

    pin->config = *config;
    pin->configured++;
    pin->level_at_configure = pin->level;
    return pin->refuse ? -1 : 0;
}

static void gpio_test_set_value(
    if_gpio_t *iface,
    bool value)
{
    ((gpio_test_pin_t *) iface)->level = value;
}

static bool gpio_test_get_value(
    if_gpio_t *iface)
{
    return ((gpio_test_pin_t *) iface)->level;
}

/* A pin whose level is the opposite of the expected start */
#define GPIO_TEST_PIN(_LEVEL)                     \
    {                                             \
        .gpio =                                   \
            {                                     \
                .configure = gpio_test_configure, \
                .set_value = gpio_test_set_value, \
                .get_value = gpio_test_get_value, \
            },                                    \
        .level = _LEVEL,                          \
    }

static const md_decl_t *gpio_test_decl(
    const char *name)
{
    int i;

    for (i = 0; i < md_get_decl_count(); i++) {
        if (strcmp(md_get_decl_by_id(i)->name, name) == 0) {
            return md_get_decl_by_id(i);
        }
    }
    return NULL;
}

/**
 * Loads a stage with the schedule <stage>_s and the bool parameter <stage>_v, true
 */
static sc_t *gpio_test_load(
    const char *stage)
{
    char cfg[256];
    char name[16];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "mod - sch_manual %s_s 1\n"
        "var %s_v bool true\n"
        "end %s\n",
        stage,
        stage,
        stage,
        stage,
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0) {
        return NULL;
    }
    snprintf(name, sizeof(name), "%s_s", stage);
    return sc_get(name);
}

/**
 * Lets the clients join the schedule, then runs it once
 */
static bool gpio_test_run(
    sc_t *sched)
{
    char reason[IDENTITY_REASON_SIZE];
    sc_timing_t before;
    sc_timing_t after;

    if (sc_start(reason) < 0) {
        return false;
    }
    sc_get_timing(sched, &before);
    sc_trigger(sched);
    rtos_delay(GPIO_TEST_WAIT_TICKS);
    sc_get_timing(sched, &after);
    return after.runs == before.runs + 1;
}

/* The pin starts off though the input is true, and its level is set before the output is enabled */
static enum greatest_test_res gpio_test_out(
    const char *stage,
    gpio_test_pin_t *pin,
    bool active_low)
{
    const md_decl_t *decl = gpio_test_decl("gpio_out");
    sc_t *sched = gpio_test_load(stage);
    char link[16];
    md_arg_t args[4];
    bool *value;

    ASSERT(decl != NULL && sched != NULL);
    snprintf(link, sizeof(link), "@%s_v", stage);
    value = (bool *) param_get_value_ptr(param_get(&link[1]));

    args[GPIO_OUT_ARG_PIN].iface = test_if_handle(&pin->gpio.header, PP_GPIO);
    args[GPIO_OUT_ARG_SCHEDULE].sched = sched;
    args[GPIO_OUT_ARG_IN].name = link;
    args[GPIO_OUT_ARG_ACTIVE_LOW].const_bool = active_low;
    ASSERT_EQ(0, decl->init(decl, "-", args, test_alloc(*decl->storage_size)));
    ASSERT_EQ(1, pin->configured);
    ASSERT_EQ(GPIO_MODE_OUT, pin->config.mode);
    ASSERT_EQ(active_low, pin->level_at_configure);
    ASSERT_EQ(active_low, pin->level);

    ASSERT(gpio_test_run(sched));
    ASSERT_EQ(!active_low, pin->level);
    *value = false;
    ASSERT(gpio_test_run(sched));
    ASSERT_EQ(active_low, pin->level);
    *value = true;
    ASSERT(gpio_test_run(sched));
    ASSERT_EQ(!active_low, pin->level);
    PASS();
}

/* @verifies nffwcom-out-5@1 */
TEST gpio_test_out_active_high(
    void)
{
    static gpio_test_pin_t pin = GPIO_TEST_PIN(true);

    CHECK_CALL(gpio_test_out("oh", &pin, false));
    PASS();
}

/* @verifies nffwcom-out-5@1 */
TEST gpio_test_out_active_low(
    void)
{
    static gpio_test_pin_t pin = GPIO_TEST_PIN(false);

    CHECK_CALL(gpio_test_out("ol", &pin, true));
    PASS();
}

/* The output is false until the first run, though the pin is active */
static enum greatest_test_res gpio_test_in(
    const char *stage,
    gpio_test_pin_t *pin,
    char *pull,
    if_gpio_pull_t expected_pull,
    bool active_low)
{
    const md_decl_t *decl = gpio_test_decl("gpio_in");
    sc_t *sched = gpio_test_load(stage);
    char link[16];
    md_arg_t args[4];
    lk_type_t type;
    const bool *out;

    ASSERT(decl != NULL && sched != NULL);
    pin->level = !active_low;

    args[GPIO_IN_ARG_PIN].iface = test_if_handle(&pin->gpio.header, PP_GPIO);
    args[GPIO_IN_ARG_SCHEDULE].sched = sched;
    args[GPIO_IN_ARG_PULL].name = pull;
    args[GPIO_IN_ARG_ACTIVE_LOW].const_bool = active_low;
    ASSERT_EQ(0, decl->init(decl, stage, args, test_alloc(*decl->storage_size)));
    ASSERT_EQ(GPIO_MODE_IN, pin->config.mode);
    ASSERT_EQ(expected_pull, pin->config.u.in.pull);

    snprintf(link, sizeof(link), "%s.out", stage);
    out = lk_find(link, &type);
    ASSERT(out != NULL);
    ASSERT_EQ(LK_TYPE_BOOL, type);
    ASSERT_FALSE(*out);
    ASSERT(gpio_test_run(sched));
    ASSERT(*out);
    pin->level = active_low;
    ASSERT(*out);
    ASSERT(gpio_test_run(sched));
    ASSERT_FALSE(*out);
    PASS();
}

TEST gpio_test_in_pulls(
    void)
{
    static gpio_test_pin_t pins[3] = {GPIO_TEST_PIN(false), GPIO_TEST_PIN(false), GPIO_TEST_PIN(false)};

    CHECK_CALL(gpio_test_in("in", &pins[0], "none", GPIO_PULL_NONE, false));
    CHECK_CALL(gpio_test_in("iu", &pins[1], "up", GPIO_PULL_UP, true));
    CHECK_CALL(gpio_test_in("id", &pins[2], "down", GPIO_PULL_DOWN, false));
    PASS();
}

/**
 * Names beside those of the pulls, which gpio_test_in_pulls() uses, and a pin that refuses
 *
 * @verifies nffwcom-dev-5@2
 */
TEST gpio_test_in_refuses(
    void)
{
    static char *const pulls[] = {"", "u", "upp", "Up", "non", "downs"};
    static gpio_test_pin_t pin = GPIO_TEST_PIN(false);
    const md_decl_t *decl = gpio_test_decl("gpio_in");
    md_arg_t args[4];
    unsigned int i;

    args[GPIO_IN_ARG_PIN].iface = test_if_handle(&pin.gpio.header, PP_GPIO);
    args[GPIO_IN_ARG_SCHEDULE].sched = gpio_test_load("ir");
    args[GPIO_IN_ARG_ACTIVE_LOW].const_bool = false;
    for (i = 0; i < sizeof(pulls) / sizeof(pulls[0]); i++) {
        args[GPIO_IN_ARG_PULL].name = pulls[i];
        ASSERT_EQ(-1, decl->init(decl, "ir", args, test_alloc(*decl->storage_size)));
    }
    ASSERT_EQ(0, pin.configured);

    pin.refuse = true;
    args[GPIO_IN_ARG_PULL].name = "up";
    ASSERT_EQ(-1, decl->init(decl, "is", args, test_alloc(*decl->storage_size)));
    ASSERT_EQ(1, pin.configured);
    PASS();
}

/* @verifies nffwcom-dev-5@2 */
TEST gpio_test_out_refuses(
    void)
{
    static gpio_test_pin_t pin = GPIO_TEST_PIN(false);
    const md_decl_t *decl = gpio_test_decl("gpio_out");
    md_arg_t args[4];

    args[GPIO_OUT_ARG_PIN].iface = test_if_handle(&pin.gpio.header, PP_GPIO);
    args[GPIO_OUT_ARG_SCHEDULE].sched = gpio_test_load("or");
    args[GPIO_OUT_ARG_IN].name = "@or_v";
    args[GPIO_OUT_ARG_ACTIVE_LOW].const_bool = false;
    pin.refuse = true;
    ASSERT_EQ(-1, decl->init(decl, "-", args, test_alloc(*decl->storage_size)));
    ASSERT_EQ(1, pin.configured);
    PASS();
}

SUITE(gpio_suite)
{
    RUN_TEST(gpio_test_out_active_high);
    RUN_TEST(gpio_test_out_active_low);
    RUN_TEST(gpio_test_in_pulls);
    RUN_TEST(gpio_test_in_refuses);
    RUN_TEST(gpio_test_out_refuses);
}

GREATEST_MAIN_DEFS();

static void gpio_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(gpio_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, gpio_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
