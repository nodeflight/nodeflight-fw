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
    ASSERT_EQ_FMT(0x000f, dshot_frame_encode_bidirectional(0), "%04x");
    ASSERT_EQ_FMT(0x82c9, dshot_frame_encode_bidirectional(1046), "%04x");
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

/**
 * Makes the edges of an answer as an ESC sends it
 *
 * @param flip a bit on the wire to invert, 0 to 20, or -1
 * @param bit_ticks time of a bit of the ESC
 * @param start counter value at the first edge
 * @return the number of edges
 */
static int dshot_test_answer(
    uint32_t *edges,
    uint16_t answer,
    int flip,
    float bit_ticks,
    uint32_t start,
    uint32_t wrap_ticks)
{
    static const uint8_t codes[16] = {
        0x19, 0x1b, 0x12, 0x13, 0x1d, 0x15, 0x16, 0x17, 0x1a, 0x09, 0x0a, 0x0b, 0x1e, 0x0d, 0x0e, 0x0f};
    uint16_t data = (answer << 4) | (~(answer ^ (answer >> 4) ^ (answer >> 8)) & 0x0f);
    uint32_t code = (codes[data >> 12] << 15) | (codes[(data >> 8) & 0x0f] << 10) | (codes[(data >> 4) & 0x0f] << 5) |
                    codes[data & 0x0f];
    bool sent = false;
    bool line = true;
    int count = 0;
    int i;

    /* The start bit low, then a change for each 1; idle, high, at the end */
    for (i = 0; i <= DSHOT_FRAME_ANSWER_BITS; i++) {
        bool level = true;

        if (i < DSHOT_FRAME_ANSWER_BITS) {
            if (i > 0 && ((code >> (20 - i)) & 1) != 0) {
                sent = !sent;
            }
            level = sent != (i == flip);
        }
        if (level != line) {
            edges[count++] = (start + (uint32_t) (i * bit_ticks + 0.5f)) % wrap_ticks;
            line = level;
        }
    }
    return count;
}

/* 0xfff has the checksum 0: codes 0f 0f 0f 19, thus 1 01111 01111 01111 11001 with the start bit */
TEST dshot_test_decode_rest(
    void)
{
    static const uint8_t runs[] = {2, 1, 1, 1, 2, 1, 1, 1, 2, 1, 1, 1, 1, 1, 3};
    uint32_t edges[DSHOT_FRAME_ANSWER_EDGES_MAX];
    uint16_t answer = 0;
    unsigned int i;

    /* 288 ticks are 4/5 of 360. The last bit, 1, is high and has no edge at its end */
    edges[0] = 1000;
    for (i = 0; i < sizeof(runs); i++) {
        edges[i + 1] = edges[i] + 288 * runs[i];
    }
    ASSERT(dshot_frame_decode_answer(edges, 16, 65536, 360, &answer));
    ASSERT_EQ_FMT(0x0fff, answer, "%03x");
    /* The first edge alone, none, and an answer without its last edge */
    ASSERT_FALSE(dshot_frame_decode_answer(edges, 0, 65536, 360, &answer));
    ASSERT_FALSE(dshot_frame_decode_answer(edges, 1, 65536, 360, &answer));
    ASSERT_FALSE(dshot_frame_decode_answer(edges, 15, 65536, 360, &answer));
    PASS();
}

/* Every answer, at the bit rates that AM32 has on the G071 (8 % slow) and the F051 (3 % fast), and at the limits; the
 * counter wraps in the answer */
TEST dshot_test_decode_all(
    void)
{
    static const float rates[] = {1.0f, 1.09f, 0.97f, 1.16f, 0.84f};
    static const uint32_t periods[] = {140, 360, 720};
    uint32_t edges[DSHOT_FRAME_ANSWER_EDGES_MAX + 1];
    unsigned int rate;
    unsigned int period;
    uint32_t value;

    for (rate = 0; rate < sizeof(rates) / sizeof(rates[0]); rate++) {
        for (period = 0; period < sizeof(periods) / sizeof(periods[0]); period++) {
            uint32_t ticks = periods[period];

            for (value = 0; value <= 0x0fff; value++) {
                uint16_t answer = 0xffff;
                int count = dshot_test_answer(
                    edges, value, -1, 0.8f * (float) ticks * rates[rate], value % (4 * ticks), 4 * ticks);

                ASSERT(count <= DSHOT_FRAME_ANSWER_EDGES_MAX);
                ASSERT(dshot_frame_decode_answer(edges, count, 4 * ticks, ticks, &answer));
                ASSERT_EQ_FMT((uint16_t) value, answer, "%03x");
            }
        }
    }
    PASS();
}

/*
 * One bit on the wire inverted changes two neighbours in the code. The checksum shows it within a nibble. It can stay
 * hidden at the start bit and between two nibbles, bits 0, 5, 10 and 15, in 500 of the 86016 cases
 */
TEST dshot_test_decode_errors(
    void)
{
    uint32_t edges[DSHOT_FRAME_ANSWER_EDGES_MAX + 1];
    uint32_t hidden = 0;
    uint32_t value;
    int flip;

    for (value = 0; value <= 0x0fff; value++) {
        for (flip = 0; flip < DSHOT_FRAME_ANSWER_BITS; flip++) {
            uint16_t answer;
            int count = dshot_test_answer(edges, value, flip, 288.0f, 0, 65536);

            if (dshot_frame_decode_answer(edges, count, 65536, 360, &answer)) {
                ASSERT(flip % 5 == 0 && flip != 20);
                hidden++;
            }
        }
    }
    ASSERT_EQ_FMT(500u, (unsigned) hidden, "%u");
    PASS();
}

TEST dshot_test_speed(
    void)
{
    float speed = -1.0f;

    ASSERT(dshot_frame_get_speed(0x0fff, &speed));
    ASSERT_EQ(0.0f, speed);
    /* 100 us: 10000 electrical revolutions per second */
    ASSERT(dshot_frame_get_speed(100, &speed));
    ASSERT_IN_RANGE(62831.85f, speed, 0.1f);
    /* 0x1f4 << 2: 2000 us */
    ASSERT(dshot_frame_get_speed((2 << 9) | 0x1f4, &speed));
    ASSERT_IN_RANGE(3141.593f, speed, 0.01f);
    /* No period, and extended telemetry of AM32: 25 degrees, and its start */
    ASSERT_FALSE(dshot_frame_get_speed(0x000, &speed));
    ASSERT_FALSE(dshot_frame_get_speed(0x219, &speed));
    ASSERT_FALSE(dshot_frame_get_speed(0xe00, &speed));
    ASSERT_IN_RANGE(3141.593f, speed, 0.01f);
    PASS();
}

SUITE(dshot_suite)
{
    RUN_TEST(dshot_test_encode);
    RUN_TEST(dshot_test_throttle);
    RUN_TEST(dshot_test_widths);
    RUN_TEST(dshot_test_decode_rest);
    RUN_TEST(dshot_test_decode_all);
    RUN_TEST(dshot_test_decode_errors);
    RUN_TEST(dshot_test_speed);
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
