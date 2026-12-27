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
 * Checks the frames of dshot_frame.c, and the module dshot on a PWM interface in memory: what it sends in each state of
 * its inputs.
 */

#include "core/config.h"
#include "core/identity.h"
#include "core/interface_types.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"
#include "module/rc_io/dshot_frame.h"
#include "module/rc_io/dshot_md.h"

#include "greatest.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DSHOT_TEST_WAIT_TICKS   20
#define DSHOT_TEST_PERIOD_TICKS 360
#define DSHOT_TEST_BURST_MAX    32
/* Returned in place of the value of a frame */
#define DSHOT_TEST_NO_FRAME  -1
#define DSHOT_TEST_BAD_FRAME -2

/* An output in memory */
typedef struct dshot_test_pwm_s {
    /* First, so the interface is the output */
    if_pwm_t pwm;
    if_pwm_cf_t config;
    bool refuse;
    bool busy;
    uint32_t sent;
    uint32_t widths[DSHOT_TEST_BURST_MAX];
} dshot_test_pwm_t;

static int dshot_test_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    dshot_test_pwm_t *output = (dshot_test_pwm_t *) iface;

    output->config = *config;
    return output->refuse ? -1 : 0;
}

static uint32_t dshot_test_get_period_ticks(
    const if_pwm_t *iface)
{
    return DSHOT_TEST_PERIOD_TICKS;
}

static int dshot_test_send(
    if_pwm_t *iface,
    const uint32_t *widths)
{
    dshot_test_pwm_t *output = (dshot_test_pwm_t *) iface;

    if (output->busy) {
        return -1;
    }
    memcpy(output->widths, widths, sizeof(uint32_t) * output->config.u.burst.pulses_count);
    output->sent++;
    return 0;
}

#define DSHOT_TEST_PWM                                           \
    {                                                            \
        .pwm =                                                   \
            {                                                    \
                .configure = dshot_test_configure,               \
                .get_period_ticks = dshot_test_get_period_ticks, \
                .send = dshot_test_send,                         \
            },                                                   \
    }

/**
 * Loads a stage with the schedule <stage>_s of the given frequency and the parameters <stage>_t (throttle) and
 * <stage>_a (armed), and starts the module on them
 *
 * @return the result of the init of the module, or -2 if the test cannot set up
 */
static int dshot_test_create(
    dshot_test_pwm_t *output,
    const char *stage,
    int frequency,
    bool armed,
    int32_t rate)
{
    char cfg[256];
    char schedule[16];
    char throttle[16];
    char arm[16];
    char reason[IDENTITY_REASON_SIZE];
    md_arg_t args[5];
    int i;

    snprintf(schedule, sizeof(schedule), "%s_s", stage);
    snprintf(throttle, sizeof(throttle), "@%s_t", stage);
    snprintf(arm, sizeof(arm), "@%s_a", stage);
    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s 0\n"
        "mod - sch_decim %s %s 1000 %d\n"
        "var %s float 0\n"
        "var %s bool %s\n"
        "end %s\n",
        stage,
        schedule,
        schedule,
        schedule,
        frequency,
        &throttle[1],
        &arm[1],
        armed ? "true" : "false",
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0) {
        return -2;
    }

    args[DSHOT_ARG_PWM].iface = &output->pwm.header;
    args[DSHOT_ARG_SCHEDULE].sched = sc_get(schedule);
    args[DSHOT_ARG_THROTTLE].name = throttle;
    args[DSHOT_ARG_ARMED].name = arm;
    args[DSHOT_ARG_RATE].const_int = rate;
    for (i = 0; i < md_get_decl_count(); i++) {
        if (strcmp(md_get_decl_by_id(i)->name, "dshot") == 0) {
            if (md_get_decl_by_id(i)->init(md_get_decl_by_id(i), "-", args) < 0) {
                return -1;
            }
            return (sc_start(reason) < 0) ? -2 : 0;
        }
    }
    return -2;
}

/**
 * Sets the inputs of the module, runs its schedule once and returns the value of the frame that it sent, or
 * DSHOT_TEST_NO_FRAME, or DSHOT_TEST_BAD_FRAME for a burst that is not a frame
 */
static int dshot_test_run(
    dshot_test_pwm_t *output,
    const char *stage,
    float throttle,
    bool armed)
{
    char name[16];
    uint32_t sent = output->sent;
    uint16_t frame = 0;
    int i;

    /* Parameters refuse a NaN, so the inputs are set through the pointers */
    snprintf(name, sizeof(name), "%s_t", stage);
    *(float *) param_get_value_ptr(param_get(name)) = throttle;
    snprintf(name, sizeof(name), "%s_a", stage);
    *(bool *) param_get_value_ptr(param_get(name)) = armed;
    snprintf(name, sizeof(name), "%s_s", stage);
    sc_trigger(sc_get(name));
    rtos_delay(DSHOT_TEST_WAIT_TICKS);

    if (output->sent == sent) {
        return DSHOT_TEST_NO_FRAME;
    }
    for (i = 0; i < output->config.u.burst.pulses_count; i++) {
        if (i >= DSHOT_FRAME_BITS) {
            if (output->widths[i] != 0) {
                return DSHOT_TEST_BAD_FRAME;
            }
        } else if (output->widths[i] == 270) {
            frame |= 0x8000 >> i;
        } else if (output->widths[i] != 135) {
            return DSHOT_TEST_BAD_FRAME;
        }
    }
    if (output->sent != sent + 1 || ((frame ^ (frame >> 4) ^ (frame >> 8) ^ (frame >> 12)) & 0x0f) != 0 ||
        (frame & 0x10) != 0) {
        return DSHOT_TEST_BAD_FRAME;
    }
    return frame >> 5;
}

/* Checksums by hand. With the telemetry bit, 48 is 0x060: 0 ^ 6 ^ 0; 1046 is 0x82c: 8 ^ 2 ^ c; 2047 is 0xffe:
 * f ^ f ^ e */
TEST dshot_test_encode(
    void)
{
    ASSERT_EQ_FMT(0x0000, dshot_frame_encode(0), "%04x");
    ASSERT_EQ_FMT(0x0606, dshot_frame_encode(48), "%04x");
    ASSERT_EQ_FMT(0x82c6, dshot_frame_encode(1046), "%04x");
    ASSERT_EQ_FMT(0xffee, dshot_frame_encode(2047), "%04x");
    PASS();
}

TEST dshot_test_throttle(
    void)
{
    ASSERT_EQ(48, dshot_frame_throttle(0.0f));
    ASSERT_EQ(48, dshot_frame_throttle(-0.0f));
    ASSERT_EQ(48, dshot_frame_throttle(-1.0f));
    ASSERT_EQ(48, dshot_frame_throttle(-INFINITY));
    ASSERT_EQ(48, dshot_frame_throttle(1e-30f));
    ASSERT_EQ(49, dshot_frame_throttle(1.0f / 1999));
    ASSERT_EQ(1048, dshot_frame_throttle(0.5f));
    ASSERT_EQ(2047, dshot_frame_throttle(0.99999f));
    ASSERT_EQ(2047, dshot_frame_throttle(1.0f));
    ASSERT_EQ(2047, dshot_frame_throttle(2.0f));
    ASSERT_EQ(2047, dshot_frame_throttle(INFINITY));
    ASSERT_EQ(0, dshot_frame_throttle(NAN));
    PASS();
}

/* 0xa001: bits 15, 13 and 0 */
TEST dshot_test_widths(
    void)
{
    uint32_t widths[DSHOT_FRAME_BITS];
    int i;

    dshot_frame_get_widths(0xa001, widths, 720);
    for (i = 0; i < DSHOT_FRAME_BITS; i++) {
        ASSERT_EQ((i == 0 || i == 2 || i == 15) ? 540 : 270, widths[i]);
    }
    PASS();
}

TEST dshot_test_armed(
    void)
{
    static dshot_test_pwm_t output = DSHOT_TEST_PWM;

    ASSERT_EQ(0, dshot_test_create(&output, "da", 1000, false, 600));
    ASSERT_EQ(PWM_MODE_BURST, output.config.mode);
    ASSERT_EQ(600000, output.config.u.burst.frequency_hz);
    /* No frame before the schedule runs */
    ASSERT_EQ(0, output.sent);
    ASSERT_EQ(0, dshot_test_run(&output, "da", 0.5f, false));
    ASSERT_EQ(48, dshot_test_run(&output, "da", 0.0f, true));
    ASSERT_EQ(1048, dshot_test_run(&output, "da", 0.5f, true));
    ASSERT_EQ(2047, dshot_test_run(&output, "da", 7.0f, true));
    ASSERT_EQ(0, dshot_test_run(&output, "da", NAN, true));
    ASSERT_EQ(48, dshot_test_run(&output, "da", -7.0f, true));
    ASSERT_EQ(0, dshot_test_run(&output, "da", 1.0f, false));

    /* A running burst skips the frame, the next run sends again */
    output.busy = true;
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(&output, "da", 1.0f, true));
    output.busy = false;
    ASSERT_EQ(2047, dshot_test_run(&output, "da", 1.0f, true));
    PASS();
}

/* armed is true from the start: stop until it was false once */
TEST dshot_test_locked(
    void)
{
    static dshot_test_pwm_t output = DSHOT_TEST_PWM;

    ASSERT_EQ(0, dshot_test_create(&output, "dl", 1000, true, 300));
    ASSERT_EQ(300000, output.config.u.burst.frequency_hz);
    ASSERT_EQ(0, dshot_test_run(&output, "dl", 0.5f, true));
    ASSERT_EQ(0, dshot_test_run(&output, "dl", 0.0f, true));
    ASSERT_EQ(0, dshot_test_run(&output, "dl", 0.5f, false));
    ASSERT_EQ(1048, dshot_test_run(&output, "dl", 0.5f, true));
    PASS();
}

/* 19 bits at 300 kbit/s take 63.3 us: 15 kHz fits, 16 kHz does not */
TEST dshot_test_period(
    void)
{
    static dshot_test_pwm_t slow = DSHOT_TEST_PWM;
    static dshot_test_pwm_t fast = DSHOT_TEST_PWM;

    ASSERT_EQ(0, dshot_test_create(&slow, "ds", 15000, false, 300));
    ASSERT_EQ(0, dshot_test_run(&slow, "ds", 0.5f, false));
    ASSERT_EQ(0, dshot_test_create(&fast, "df", 16000, false, 300));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(&fast, "df", 0.5f, false));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(&fast, "df", 0.5f, true));
    PASS();
}

TEST dshot_test_refuses(
    void)
{
    static dshot_test_pwm_t output = DSHOT_TEST_PWM;
    static dshot_test_pwm_t refusing = DSHOT_TEST_PWM;

    ASSERT_EQ(-1, dshot_test_create(&output, "dr", 1000, false, 450));
    refusing.refuse = true;
    ASSERT_EQ(-1, dshot_test_create(&refusing, "dq", 1000, false, 600));
    PASS();
}

SUITE(dshot_suite)
{
    RUN_TEST(dshot_test_encode);
    RUN_TEST(dshot_test_throttle);
    RUN_TEST(dshot_test_widths);
    RUN_TEST(dshot_test_armed);
    RUN_TEST(dshot_test_locked);
    RUN_TEST(dshot_test_period);
    RUN_TEST(dshot_test_refuses);
}

GREATEST_MAIN_DEFS();

static void dshot_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(dshot_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, dshot_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
