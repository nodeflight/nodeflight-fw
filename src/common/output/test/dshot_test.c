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
 * Checks the frames of dshot_frame.c, and the modules dshot and dshot_bidir on a PWM interface in memory: what they
 * send in each state of their inputs, and what dshot_bidir makes of an answer.
 */

#include "core/config.h"
#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/log.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_fault.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "integration/task_memory.h"
#include "lib/arming.h"
#include "common/output/dshot_frame.h"
#include "common/output/dshot_md.h"
#include "model_time_sim.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DSHOT_TEST_WAIT_TICKS 20
/* Stop frames after the first run */
#define DSHOT_TEST_START_MS     3000
#define DSHOT_TEST_PERIOD_TICKS 360
#define DSHOT_TEST_BURST_MAX    32
/* Time between two runs, above that of a frame with its answer at both rates */
#define DSHOT_TEST_INTERVAL_US 200

/* Returned in place of the value of a frame */
#define DSHOT_TEST_NO_FRAME  -1
#define DSHOT_TEST_BAD_FRAME -2
/* In place of the pole pairs: the module dshot */
#define DSHOT_TEST_ONE_WAY -1

/* An output in memory */
typedef struct dshot_test_pwm_s {
    /* First, so the interface is the output */
    if_pwm_t pwm;
    if_pwm_cf_t config;
    bool refuse;
    bool busy;
    /* The inputs of the module: the next load resets the tables that find them by name */
    float *throttle;
    bool *armed;
    sc_t *sched;
    sc_t *permit_sched;
    arming_permit_t *permit;
    uint32_t sent;
    uint32_t widths[DSHOT_TEST_BURST_MAX];
    /* What receive() gives: a count of widths, 0 or -1 */
    int answer_count;
    uint32_t answer[DSHOT_FRAME_ANSWER_BITS];
    /* An ESC that answers each burst with esc_count widths of esc_answer, until esc_us after the send(); 0 for none */
    uint32_t esc_us;
    int esc_count;
    uint32_t esc_answer[DSHOT_FRAME_ANSWER_BITS];
    model_time_t sent_at;
    /* Bursts that started while the ESC still answered */
    uint32_t collisions;
} dshot_test_pwm_t;

static int dshot_test_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    dshot_test_pwm_t *output = (dshot_test_pwm_t *) iface;

    output->config = *config;
    return output->refuse ? -1 : 0;
}

/* The bursts of both modes */
static const if_pwm_burst_cf_t *dshot_test_get_burst(
    const dshot_test_pwm_t *output)
{
    return (output->config.mode == PWM_MODE_BURST) ? &output->config.u.burst : &output->config.u.burst_capture.burst;
}

static uint32_t dshot_test_get_period_ticks(
    const if_pwm_t *iface)
{
    return DSHOT_TEST_PERIOD_TICKS;
}

static bool dshot_test_is_answering(
    const dshot_test_pwm_t *output)
{
    return output->sent > 0 && model_time_elapsed_us(model_time_now(), output->sent_at) < output->esc_us;
}

static int dshot_test_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    dshot_test_pwm_t *output = (dshot_test_pwm_t *) iface;

    if (output->busy || count != dshot_test_get_burst(output)->pulses_count) {
        return -1;
    }
    task_memory_read(output->widths, widths, sizeof(uint32_t) * count);
    output->collisions += dshot_test_is_answering(output);
    output->sent_at = model_time_now();
    output->sent++;
    output->answer_count = output->esc_count;
    memcpy(output->answer, output->esc_answer, sizeof(uint32_t) * output->esc_count);
    return 0;
}

static int dshot_test_receive(
    if_pwm_t *iface,
    uint32_t *widths,
    uint16_t count)
{
    dshot_test_pwm_t *output = (dshot_test_pwm_t *) iface;
    int answer_count = output->answer_count < count ? output->answer_count : count;

    if (dshot_test_is_answering(output)) {
        /* The edges so far */
        answer_count /= 2;
    }
    if (answer_count > 0) {
        task_memory_write(widths, output->answer, sizeof(uint32_t) * answer_count);
        output->answer_count = 0;
    }
    return answer_count;
}

#define DSHOT_TEST_PWM                                           \
    {                                                            \
        .pwm =                                                   \
            {                                                    \
                .configure = dshot_test_configure,               \
                .get_period_ticks = dshot_test_get_period_ticks, \
                .send = dshot_test_send,                         \
                .receive = dshot_test_receive,                   \
            },                                                   \
    }

/**
 * Loads a stage with the schedule <stage>_s of the given frequency, the parameters <stage>_t (throttle) and <stage>_a
 * (armed), and the permit <stage>_p.out, which follows <stage>_a on the schedule <stage>_q, and starts the module on
 * them
 *
 * @param pole_pairs of dshot_bidir with the instance name <stage>, or DSHOT_TEST_ONE_WAY for dshot
 * @return the result of the init of the module, or -2 if the test cannot set up
 */
static int dshot_test_create(
    dshot_test_pwm_t *output,
    const char *stage,
    int frequency,
    bool armed,
    int32_t rate,
    int32_t pole_pairs)
{
    char cfg[512];
    char schedule[16];
    char throttle[16];
    char arm[16];
    char name[16];
    char reason[IDENTITY_REASON_SIZE];
    md_arg_t args[6];
    bool bidir = pole_pairs != DSHOT_TEST_ONE_WAY;
    lk_type_t type;
    const char *module = bidir ? "dshot_bidir" : "dshot";
    int i;

    snprintf(schedule, sizeof(schedule), "%s_s", stage);
    snprintf(throttle, sizeof(throttle), "@%s_t", stage);
    snprintf(arm, sizeof(arm), "%s_p.out", stage);
    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s 0\n"
        "mod - sch_manual %s %d\n"
        "var %s float 0\n"
        "var %s_a bool %s\n"
        "sch %s_q 0\n"
        "mod - sch_manual %s_q 100\n"
        "mod %s_p arming_from_bool %s_q @%s_a\n"
        "end %s\n",
        stage,
        schedule,
        schedule,
        frequency,
        &throttle[1],
        stage,
        armed ? "true" : "false",
        stage,
        stage,
        stage,
        stage,
        stage,
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0) {
        return -2;
    }

    output->throttle = (float *) param_get_value_ptr(param_get(&throttle[1]));
    snprintf(name, sizeof(name), "%s_a", stage);
    output->armed = (bool *) param_get_value_ptr(param_get(name));
    output->sched = sc_get(schedule);
    snprintf(name, sizeof(name), "%s_q", stage);
    output->permit_sched = sc_get(name);
    output->permit = (arming_permit_t *) lk_find(arm, &type);

    args[DSHOT_ARG_PWM].iface = test_if_handle(&output->pwm.header, PP_PWM);
    args[DSHOT_ARG_SCHEDULE].sched = output->sched;
    args[DSHOT_ARG_THROTTLE].name = throttle;
    args[DSHOT_ARG_ARMED].name = arm;
    args[DSHOT_ARG_RATE].const_int = rate;
    /* dshot_bidir has the arguments of dshot, then its own */
    args[DSHOT_DSHOT_BIDIR_ARG_POLE_PAIRS].const_int = pole_pairs;
    for (i = 0; i < md_get_decl_count(); i++) {
        if (strcmp(md_get_decl_by_id(i)->name, module) == 0) {
            const md_decl_t *md = md_get_decl_by_id(i);

            if (md->init(md, stage, args, test_alloc(*md->storage_size)) < 0) {
                return -1;
            }
            return (lk_connect(reason) < 0 || sc_start(reason) < 0) ? -2 : 0;
        }
    }
    return -2;
}

/**
 * Lets the model time go on; it stands still otherwise, so a permit does not expire on a busy host
 */
static void dshot_test_advance_us(
    uint64_t us)
{
    model_time_set((model_time_t) {.us = model_time_now().us + us});
}

static void dshot_test_advance(
    uint32_t ms)
{
    dshot_test_advance_us(ms * UINT64_C(1000));
}

/**
 * Runs the schedule of the module once, interval_us after the last run, and returns the value of the frame that it
 * sent, or DSHOT_TEST_NO_FRAME, or DSHOT_TEST_BAD_FRAME for a burst that is not a frame. The permit is not renewed
 */
static int dshot_test_run_after(
    dshot_test_pwm_t *output,
    uint32_t interval_us)
{
    uint32_t sent = output->sent;
    uint16_t frame = 0;
    /* The checksum of bidirectional DShot is inverted */
    uint16_t check = (output->config.mode == PWM_MODE_BURST_CAPTURE) ? 0x0f : 0;
    int i;

    dshot_test_advance_us(interval_us);
    sc_trigger(output->sched);
    rtos_delay(DSHOT_TEST_WAIT_TICKS);

    if (output->sent == sent) {
        return DSHOT_TEST_NO_FRAME;
    }
    for (i = 0; i < dshot_test_get_burst(output)->pulses_count; i++) {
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
    if (output->sent != sent + 1 || ((frame ^ (frame >> 4) ^ (frame >> 8) ^ (frame >> 12)) & 0x0f) != check ||
        (frame & 0x10) != 0) {
        return DSHOT_TEST_BAD_FRAME;
    }
    return frame >> 5;
}

static int dshot_test_run_only(
    dshot_test_pwm_t *output)
{
    return dshot_test_run_after(output, DSHOT_TEST_INTERVAL_US);
}

/**
 * Sets the inputs of the module, renews or revokes the permit, and returns the result of dshot_test_run_only()
 */
static int dshot_test_run(
    dshot_test_pwm_t *output,
    float throttle,
    bool armed)
{
    /* Parameters refuse a NaN, so the inputs are set through the pointers */
    *output->throttle = throttle;
    *output->armed = armed;
    sc_trigger(output->permit_sched);
    rtos_delay(DSHOT_TEST_WAIT_TICKS);
    return dshot_test_run_only(output);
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

/* @verifies nffwcom-out-4@1 */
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

/* The instances that the tests of the frames share: the stop frames at the start take 3 s, once for both */
static dshot_test_pwm_t dshot_test_one_way = DSHOT_TEST_PWM;
static dshot_test_pwm_t dshot_test_two_way = DSHOT_TEST_PWM;

/**
 * Only stop for 3 s from the first run on, also with a valid permit; then the permit decides, without a disarm first
 *
 * @verifies nffwcom-out-6@1
 * @verifies nffwcom-out-3@1
 */
TEST dshot_test_start(
    void)
{
    dshot_test_pwm_t *one = &dshot_test_one_way;
    dshot_test_pwm_t *two = &dshot_test_two_way;

    ASSERT_EQ(0, dshot_test_create(one, "da", 1000, true, 600, DSHOT_TEST_ONE_WAY));
    ASSERT_EQ(PWM_MODE_BURST, one->config.mode);
    ASSERT_EQ(600000, one->config.u.burst.frequency_hz);
    ASSERT_EQ(0, dshot_test_create(two, "db", 1000, true, 600, 7));
    ASSERT_EQ(PWM_MODE_BURST_CAPTURE, two->config.mode);
    ASSERT_EQ(600000, two->config.u.burst_capture.burst.frequency_hz);
    ASSERT_EQ(DSHOT_FRAME_BITS, two->config.u.burst_capture.burst.pulses_count);
    ASSERT_EQ(DSHOT_FRAME_ANSWER_BITS, two->config.u.burst_capture.widths_count);
    /* No frame before the schedule runs, and the time counts from its first run */
    rtos_delay(rtos_ms_to_ticks(200));
    ASSERT_EQ(0, one->sent);
    ASSERT_EQ(0, two->sent);

    dshot_test_advance(DSHOT_TEST_START_MS);
    ASSERT_EQ(0, dshot_test_run(one, 0.5f, true));
    ASSERT_EQ(0, dshot_test_run(two, 0.5f, true));
    dshot_test_advance(DSHOT_TEST_START_MS - 1);
    ASSERT_EQ(0, dshot_test_run(one, 0.5f, true));
    ASSERT_EQ(0, dshot_test_run(two, 0.5f, true));
    dshot_test_advance(1);
    ASSERT_EQ(0, dshot_test_run(one, NAN, true));
    ASSERT_EQ(1048, dshot_test_run(one, 0.5f, true));
    ASSERT_EQ(1048, dshot_test_run(two, 0.5f, true));
    PASS();
}

/**
 * The motor turns with a permit, and stops when the permit is revoked, and when nobody renews it
 *
 * @verifies nffw-safe-1@2
 * @verifies nffwcom-out-1@1
 * @verifies nffwcom-out-3@1
 */
TEST dshot_test_armed(
    dshot_test_pwm_t *output)
{
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(48, dshot_test_run(output, 0.0f, true));
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(2047, dshot_test_run(output, 7.0f, true));
    ASSERT_EQ(0, dshot_test_run(output, NAN, true));
    ASSERT_EQ(48, dshot_test_run(output, -7.0f, true));
    ASSERT_EQ(0, dshot_test_run(output, 1.0f, false));

    /* The permit is not renewed: valid at first, then expired */
    ASSERT_EQ(2047, dshot_test_run(output, 1.0f, true));
    dshot_test_advance_us((ARMING_LIFETIME_MS - 1) * 1000 - 2 * DSHOT_TEST_INTERVAL_US);
    ASSERT_EQ(2047, dshot_test_run_only(output));
    dshot_test_advance(1);
    ASSERT_EQ(0, dshot_test_run_only(output));
    /* Also after 2^32 ms, when the first word of the permit is young again. The run before: no pause of the schedule */
    dshot_test_advance(UINT32_MAX - ARMING_LIFETIME_MS);
    ASSERT_EQ(0, dshot_test_run_only(output));
    dshot_test_advance(1);
    ASSERT_EQ(0, dshot_test_run_only(output));

    /* A running burst skips the frame, the next run sends again */
    output->busy = true;
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 1.0f, true));
    output->busy = false;
    ASSERT_EQ(2047, dshot_test_run(output, 1.0f, true));
    PASS();
}

/**
 * One wrong bit of a valid permit stops the motor, and the motor turns again with the right bit
 *
 * @verifies nffwcom-out-1@1
 */
TEST dshot_test_damaged(
    dshot_test_pwm_t *output)
{
    int bit;

    /* The time of the tests before is a pause of the schedule */
    ASSERT_EQ(0, dshot_test_run(output, 1.0f, false));
    ASSERT_EQ(2047, dshot_test_run(output, 1.0f, true));
    for (bit = 0; bit < 64; bit++) {
        rtos_atomic_u32_t *word = &output->permit->words[bit / 32];

        rtos_atomic_u32_store(word, rtos_atomic_u32_load(word) ^ UINT32_C(1) << bit % 32);
        ASSERT_EQ(0, dshot_test_run_only(output));
        rtos_atomic_u32_store(word, rtos_atomic_u32_load(word) ^ UINT32_C(1) << bit % 32);
        ASSERT_EQ(2047, dshot_test_run_only(output));
    }
    PASS();
}

/* A pause of the schedule while the permit is renewed: from the lifetime of a permit on, only stop until the permit has
 * been invalid once */
TEST dshot_test_pause(
    dshot_test_pwm_t *output)
{
    int i;

    ASSERT_EQ(0, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));
    dshot_test_advance(ARMING_LIFETIME_MS - 1);
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));

    dshot_test_advance(ARMING_LIFETIME_MS);
    for (i = 0; i < 5; i++) {
        ASSERT_EQ(0, dshot_test_run(output, 0.5f, true));
        dshot_test_advance(ARMING_LIFETIME_MS / 2);
    }
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));

    /* The permit was invalid during the pause only: the module has not seen it */
    *output->armed = false;
    sc_trigger(output->permit_sched);
    rtos_delay(DSHOT_TEST_WAIT_TICKS);
    dshot_test_advance(ARMING_LIFETIME_MS);
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));
    PASS();
}

/* The last line of the log about a schedule that is too fast, and how many there were */
static char dshot_test_log_line[LOG_MAX_LEN + 1];
static uint32_t dshot_test_log_count;

static void dshot_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    if (strstr(message, "faster than frames") != NULL) {
        snprintf(dshot_test_log_line, sizeof(dshot_test_log_line), "%s", message);
        dshot_test_log_count++;
    }
}

/**
 * Checks that the first of each frame_runs runs has a frame and the others have none, and that the log has one line
 * about it at the start if frame_runs is more than 1
 *
 * @verifies nffwcom-dev-6@1
 * @verifies nffwcom-dev-7@1
 */
TEST dshot_test_period(
    const char *stage,
    int frequency,
    int32_t rate,
    int32_t pole_pairs,
    uint32_t frame_runs)
{
    dshot_test_pwm_t *output = test_alloc(sizeof(*output));
    uint32_t logged = dshot_test_log_count;
    char line[LOG_MAX_LEN + 1];
    uint32_t i;

    *output = (dshot_test_pwm_t) DSHOT_TEST_PWM;
    ASSERT_EQ(0, dshot_test_create(output, stage, frequency, false, rate, pole_pairs));
    for (i = 0; i < 2 * frame_runs + 1; i++) {
        ASSERT_EQ_FMT((i % frame_runs == 0) ? 0 : DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, false), "%d");
    }
    ASSERT_EQ_FMT((unsigned) (frame_runs > 1), (unsigned) (dshot_test_log_count - logged), "%u");
    ASSERT_EQ_FMT((unsigned) (frame_runs > 1), (unsigned) fault_monitor_test_count("dshot.rate", stage), "%u");
    if (frame_runs > 1) {
        snprintf(
            line, sizeof(line), "[dshot error]: Schedule faster than frames, sends 1 of %u", (unsigned) frame_runs);
        ASSERT_STR_EQ(line, dshot_test_log_line);
    }
    PASS();
}

/**
 * Three runs for a frame: the runs without one change neither the start time nor the answer to the permit
 *
 * @verifies nffwcom-dev-6@1
 */
TEST dshot_test_fast(
    const char *stage,
    int frequency,
    int32_t pole_pairs)
{
    dshot_test_pwm_t *output = test_alloc(sizeof(*output));
    int i;

    *output = (dshot_test_pwm_t) DSHOT_TEST_PWM;
    ASSERT_EQ(0, dshot_test_create(output, stage, frequency, true, 300, pole_pairs));

    /* The start time counts from the first run, and the first frame after it follows the permit */
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, true));
    dshot_test_advance(DSHOT_TEST_START_MS - 1);
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, true));
    dshot_test_advance(1);
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));

    /* The permit ends right after a frame: the next one is a stop. A frame has the throttle of its own run */
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(2047, dshot_test_run(output, 1.0f, true));

    /* A pause: only stop, also if the first runs after it have no frame, until a frame has seen no permit */
    dshot_test_advance(ARMING_LIFETIME_MS);
    for (i = 0; i < 3; i++) {
        ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
        ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
        ASSERT_EQ(0, dshot_test_run(output, 0.5f, true));
    }
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, false));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(output, 0.5f, true));
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));
    PASS();
}

/**
 * The rates beside the two of the protocol are refused, and an output that refuses. The tests before use both rates
 *
 * @verifies nffwcom-dev-5@2
 */
TEST dshot_test_refuses(
    int32_t pole_pairs,
    char stage)
{
    static const int32_t rates[] = {299, 301, 450, 599, 601, 0, -300, -600};
    dshot_test_pwm_t *output = test_alloc(sizeof(*output));
    char name[4] = {'r', stage, '0'};
    unsigned int i;

    *output = (dshot_test_pwm_t) DSHOT_TEST_PWM;
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        name[2] = '0' + i;
        ASSERT_EQ(-1, dshot_test_create(output, name, 1000, false, rates[i], pole_pairs));
    }
    output->refuse = true;
    name[2] = 'r';
    ASSERT_EQ(-1, dshot_test_create(output, name, 1000, false, 600, pole_pairs));
    PASS();
}

/**
 * Makes the widths of an answer as an ESC sends it
 *
 * @param flip a bit on the wire to invert, 0 to 20, or -1
 * @param bit_ticks time of a bit of the ESC
 * @return the number of widths
 */
static int dshot_test_answer(
    uint32_t *widths,
    uint16_t answer,
    int flip,
    float bit_ticks)
{
    static const uint8_t codes[16] = {
        0x19, 0x1b, 0x12, 0x13, 0x1d, 0x15, 0x16, 0x17, 0x1a, 0x09, 0x0a, 0x0b, 0x1e, 0x0d, 0x0e, 0x0f};
    uint16_t data = (answer << 4) | (~(answer ^ (answer >> 4) ^ (answer >> 8)) & 0x0f);
    uint32_t code = (codes[data >> 12] << 15) | (codes[(data >> 8) & 0x0f] << 10) | (codes[(data >> 4) & 0x0f] << 5) |
                    codes[data & 0x0f];
    bool sent = false;
    bool line = true;
    uint32_t last = 0;
    int count = -1;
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
            uint32_t edge = (uint32_t) (i * bit_ticks + 0.5f);

            /* The first edge ends no width */
            if (count >= 0) {
                widths[count] = edge - last;
            }
            count++;
            last = edge;
            line = level;
        }
    }
    return count;
}

/**
 * 0xfff has the checksum 0: codes 0f 0f 0f 19, thus 1 01111 01111 01111 11001 with the start bit
 *
 * @verifies nffwcom-out-8@2
 */
TEST dshot_test_decode_rest(
    void)
{
    static const uint8_t runs[] = {2, 1, 1, 1, 2, 1, 1, 1, 2, 1, 1, 1, 1, 1, 3};
    uint32_t widths[DSHOT_FRAME_ANSWER_BITS];
    uint16_t answer = 0;
    unsigned int i;

    /* 288 ticks are 4/5 of 360. The last bit, 1, is high and has no edge at its end */
    for (i = 0; i < sizeof(runs); i++) {
        widths[i] = 288 * runs[i];
    }
    ASSERT(dshot_frame_decode_answer(widths, 15, 360, &answer));
    ASSERT_EQ_FMT(0x0fff, answer, "%03x");
    /* An edge long after the end makes the last level too long */
    widths[15] = 5000;
    ASSERT_FALSE(dshot_frame_decode_answer(widths, 16, 360, &answer));
    /* No answer, a burst that is running, and an answer without its last edge */
    ASSERT_FALSE(dshot_frame_decode_answer(widths, 0, 360, &answer));
    ASSERT_FALSE(dshot_frame_decode_answer(widths, -1, 360, &answer));
    ASSERT_FALSE(dshot_frame_decode_answer(widths, 14, 360, &answer));
    /* 5 times this width overflows to 288 */
    widths[1] = 858993517;
    ASSERT_FALSE(dshot_frame_decode_answer(widths, 15, 360, &answer));
    PASS();
}

/* Every answer, at the bit times that AM32 has on the G071 (9 % longer bits) and the F051 (3 % shorter), and at
 * the limits */
TEST dshot_test_decode_all(
    void)
{
    static const float lengths[] = {1.0f, 1.09f, 0.97f, 1.16f, 0.84f};
    static const uint32_t periods[] = {140, 360, 720};
    uint32_t widths[DSHOT_FRAME_ANSWER_BITS];
    unsigned int length;
    unsigned int period;
    uint32_t value;

    for (length = 0; length < sizeof(lengths) / sizeof(lengths[0]); length++) {
        for (period = 0; period < sizeof(periods) / sizeof(periods[0]); period++) {
            uint32_t ticks = periods[period];

            for (value = 0; value <= 0x0fff; value++) {
                uint16_t answer = 0xffff;
                int count = dshot_test_answer(widths, value, -1, 0.8f * (float) ticks * lengths[length]);

                ASSERT(count <= DSHOT_FRAME_ANSWER_BITS);
                ASSERT(dshot_frame_decode_answer(widths, count, ticks, &answer));
                ASSERT_EQ_FMT((uint16_t) value, answer, "%03x");
            }
        }
    }
    PASS();
}

/**
 * One bit on the wire inverted changes two neighbours in the code. The checksum shows it within a nibble. It can stay
 * hidden at the start bit and between two nibbles, bits 0, 5, 10 and 15, in 500 of the 86016 cases
 *
 * @verifies nffwcom-out-8@2
 */
TEST dshot_test_decode_errors(
    void)
{
    uint32_t widths[DSHOT_FRAME_ANSWER_BITS];
    uint32_t hidden = 0;
    uint32_t value;
    int flip;

    for (value = 0; value <= 0x0fff; value++) {
        for (flip = 0; flip < DSHOT_FRAME_ANSWER_BITS; flip++) {
            uint16_t answer;
            int count = dshot_test_answer(widths, value, flip, 288.0f);

            if (dshot_frame_decode_answer(widths, count, 360, &answer)) {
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

/* Gives the module the 12 bits of an answer and runs it once with the motor stopped */
static int dshot_test_run_answer(
    dshot_test_pwm_t *output,
    uint16_t answer)
{
    output->answer_count = dshot_test_answer(output->answer, answer, -1, 288.0f);
    return dshot_test_run(output, 0.0f, false);
}

/* @verifies nffwcom-out-8@2 */
TEST dshot_test_bidir(
    void)
{
    dshot_test_pwm_t *output = &dshot_test_two_way;
    lk_type_t type;
    const float *speed = lk_find("db.speed", &type);
    const bool *valid;

    ASSERT_EQ(LK_TYPE_FLOAT, type);
    valid = lk_find("db.valid", &type);
    ASSERT_EQ(LK_TYPE_BOOL, type);

    /* No answer so far */
    ASSERT_FALSE(*valid);
    ASSERT_EQ(0.0f, *speed);

    /* 100 us: 62831.85 rad/s electrical */
    ASSERT_EQ(0, dshot_test_run_answer(output, 100));
    ASSERT(*valid);
    ASSERT_IN_RANGE(8975.979f, *speed, 0.01f);
    /* No answer, a running burst, and an answer without a speed: the last speed stays */
    ASSERT_EQ(0, dshot_test_run(output, 0.0f, false));
    ASSERT_FALSE(*valid);
    ASSERT_IN_RANGE(8975.979f, *speed, 0.01f);
    ASSERT_EQ(0, dshot_test_run_answer(output, 100));
    ASSERT(*valid);
    output->answer_count = -1;
    ASSERT_EQ(0, dshot_test_run(output, 0.0f, false));
    ASSERT_FALSE(*valid);
    ASSERT_EQ(0, dshot_test_run_answer(output, 0x219));
    ASSERT_FALSE(*valid);
    ASSERT_IN_RANGE(8975.979f, *speed, 0.01f);
    /* At rest */
    ASSERT_EQ(0, dshot_test_run_answer(output, 0x0fff));
    ASSERT(*valid);
    ASSERT_EQ(0.0f, *speed);
    PASS();
}

/**
 * A run without a frame leaves the capture alone, which receive() would end, and keeps the outputs
 *
 * @verifies nffwcom-dev-6@1
 */
TEST dshot_test_bidir_fast(
    void)
{
    static dshot_test_pwm_t output = DSHOT_TEST_PWM;
    lk_type_t type;
    const float *speed;
    const bool *valid;

    ASSERT_EQ(0, dshot_test_create(&output, "dd", 7000, false, 300, 7));
    speed = lk_find("dd.speed", &type);
    valid = lk_find("dd.valid", &type);

    ASSERT_EQ(0, dshot_test_run(&output, 0.0f, false));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run_answer(&output, 100));
    ASSERT(output.answer_count > 0);
    ASSERT_FALSE(*valid);
    ASSERT_EQ(0, dshot_test_run(&output, 0.0f, false));
    ASSERT(*valid);
    ASSERT_IN_RANGE(8975.979f, *speed, 0.01f);
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run(&output, 0.0f, false));
    ASSERT(*valid);
    ASSERT_EQ(0, dshot_test_run(&output, 0.0f, false));
    ASSERT_FALSE(*valid);
    PASS();
}

static void dshot_test_set_permit(
    dshot_test_pwm_t *output,
    bool armed)
{
    *output->armed = armed;
    sc_trigger(output->permit_sched);
    rtos_delay(DSHOT_TEST_WAIT_TICKS);
}

/**
 * Loads a dshot_bidir with an ESC that answers until esc_us after each send(), or never for 0, and runs it until it
 * sends the throttle 0.5
 *
 * @param answer the 12 bits of each answer
 */
static enum greatest_test_res dshot_test_start_esc(
    dshot_test_pwm_t *output,
    const char *stage,
    int frequency,
    int32_t rate,
    uint32_t esc_us,
    uint16_t answer)
{
    *output = (dshot_test_pwm_t) DSHOT_TEST_PWM;
    output->esc_us = esc_us;
    output->esc_count = (esc_us > 0) ? dshot_test_answer(output->esc_answer, answer, -1, 288.0f) : 0;
    ASSERT_EQ(0, dshot_test_create(output, stage, frequency, true, rate, 7));
    ASSERT_EQ(0, dshot_test_run(output, 0.5f, true));
    dshot_test_advance(DSHOT_TEST_START_MS);
    ASSERT_EQ(1048, dshot_test_run(output, 0.5f, true));
    PASS();
}

/**
 * Runs closer together than a frame with its answer: no frame meets an answer, and one after the end of the answer is
 * sent
 *
 * @verifies nffwcom-out-8@2
 */
TEST dshot_test_bidir_jitter(
    void)
{
    dshot_test_pwm_t *output = test_alloc(sizeof(*output));
    lk_type_t type;
    const bool *valid;

    /* 8 kHz and a slow ESC: a run that is late, and the next one in time */
    CHECK_CALL(dshot_test_start_esc(output, "j1", 8000, 600, 92, 100));
    valid = lk_find("j1.valid", &type);
    ASSERT_EQ(1048, dshot_test_run_after(output, 125));
    ASSERT(*valid);
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run_after(output, 85));
    ASSERT_FALSE(*valid);
    ASSERT_EQ(1048, dshot_test_run_after(output, 165));
    ASSERT_EQ(1048, dshot_test_run_after(output, 125));
    ASSERT(*valid);
    ASSERT_EQ(0, output->collisions);

    /* 10 kHz and a nominal ESC: the answer is complete before the limit. Also one without a speed */
    CHECK_CALL(dshot_test_start_esc(output, "j2", 10000, 600, 85, 100));
    valid = lk_find("j2.valid", &type);
    ASSERT_EQ(1048, dshot_test_run_after(output, 86));
    ASSERT(*valid);
    ASSERT_EQ(0, output->collisions);
    CHECK_CALL(dshot_test_start_esc(output, "j3", 10000, 600, 85, 0x219));
    valid = lk_find("j3.valid", &type);
    ASSERT_EQ(1048, dshot_test_run_after(output, 86));
    ASSERT_FALSE(*valid);
    ASSERT_EQ(0, output->collisions);
    PASS();
}

/**
 * Without an answer, the runs before the limit send nothing and do not move it: the first one after it sends, and
 * sends a stop if the permit has ended meanwhile
 *
 * @verifies nffwcom-out-1@1
 */
TEST dshot_test_bidir_early_stop(
    const char *stage,
    int frequency,
    int32_t rate,
    uint32_t limit_us)
{
    dshot_test_pwm_t *output = test_alloc(sizeof(*output));
    int i;

    CHECK_CALL(dshot_test_start_esc(output, stage, frequency, rate, 0, 0));
    dshot_test_set_permit(output, false);
    for (i = 0; i < 3; i++) {
        ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run_after(output, 20));
    }
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run_after(output, limit_us - 61));
    ASSERT_EQ(0, dshot_test_run_after(output, 1));
    PASS();
}

/**
 * Two channels of a timer: a late answer of one holds back only its own frame
 */
TEST dshot_test_bidir_two_channels(
    void)
{
    dshot_test_pwm_t *slow = test_alloc(sizeof(*slow));
    dshot_test_pwm_t *nominal = test_alloc(sizeof(*nominal));

    CHECK_CALL(dshot_test_start_esc(slow, "c1", 10000, 600, 92, 100));
    CHECK_CALL(dshot_test_start_esc(nominal, "c2", 10000, 600, 85, 100));
    /* The start of the second one was a pause of the first one */
    ASSERT_EQ(0, dshot_test_run(slow, 0.5f, false));
    ASSERT_EQ(1048, dshot_test_run(slow, 0.5f, true));
    ASSERT_EQ(1048, dshot_test_run_after(nominal, 0));
    ASSERT_EQ(DSHOT_TEST_NO_FRAME, dshot_test_run_after(slow, 88));
    ASSERT_EQ(1048, dshot_test_run_after(nominal, 0));
    ASSERT_EQ(1048, dshot_test_run_after(slow, 100));
    ASSERT_EQ(1048, dshot_test_run_after(nominal, 0));
    ASSERT_EQ(0, slow->collisions + nominal->collisions);
    PASS();
}

/**
 * The lowest number of pole pairs, 1, is in the tests of the period
 *
 * @verifies nffwcom-dev-5@2
 */
TEST dshot_test_pole_pairs(
    void)
{
    static dshot_test_pwm_t output = DSHOT_TEST_PWM;

    ASSERT_EQ(-1, dshot_test_create(&output, "de", 1000, false, 600, 0));
    ASSERT_EQ(-1, dshot_test_create(&output, "dg", 1000, false, 600, -2));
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
    RUN_TEST(dshot_test_start);
    /* Next, as it finds the outputs by name in the last load */
    RUN_TEST(dshot_test_bidir);
    RUN_TESTp(dshot_test_armed, &dshot_test_one_way);
    RUN_TESTp(dshot_test_armed, &dshot_test_two_way);
    RUN_TESTp(dshot_test_damaged, &dshot_test_one_way);
    RUN_TESTp(dshot_test_damaged, &dshot_test_two_way);
    RUN_TESTp(dshot_test_pause, &dshot_test_one_way);
    RUN_TESTp(dshot_test_pause, &dshot_test_two_way);
    /* 19 bits at 300 kbit/s take 63.3 us, at 600 kbit/s 31.7 us */
    RUN_TESTp(dshot_test_period, "p0", 15000, 300, DSHOT_TEST_ONE_WAY, 1);
    RUN_TESTp(dshot_test_period, "p1", 16000, 300, DSHOT_TEST_ONE_WAY, 2);
    RUN_TESTp(dshot_test_period, "p2", 31000, 300, DSHOT_TEST_ONE_WAY, 2);
    RUN_TESTp(dshot_test_period, "p3", 32000, 300, DSHOT_TEST_ONE_WAY, 3);
    RUN_TESTp(dshot_test_period, "p4", 31000, 600, DSHOT_TEST_ONE_WAY, 1);
    RUN_TESTp(dshot_test_period, "p5", 1000000, 600, DSHOT_TEST_ONE_WAY, 32);
    /* With the answer 162 us, and 99 us */
    RUN_TESTp(dshot_test_period, "p6", 6000, 300, 1, 1);
    RUN_TESTp(dshot_test_period, "p7", 7000, 300, 1, 2);
    RUN_TESTp(dshot_test_period, "p8", 13000, 300, 1, 3);
    RUN_TESTp(dshot_test_period, "p9", 10000, 600, 1, 1);
    RUN_TESTp(dshot_test_period, "pa", 11000, 600, 1, 2);
    RUN_TESTp(dshot_test_fast, "f1", 32000, DSHOT_TEST_ONE_WAY);
    RUN_TESTp(dshot_test_fast, "f2", 13000, 1);
    greatest_set_test_suffix("one_way");
    RUN_TESTp(dshot_test_refuses, DSHOT_TEST_ONE_WAY, 'a');
    greatest_set_test_suffix("bidir");
    RUN_TESTp(dshot_test_refuses, 7, 'b');
    RUN_TEST(dshot_test_bidir_fast);
    RUN_TEST(dshot_test_bidir_jitter);
    RUN_TESTp(dshot_test_bidir_early_stop, "e1", 10000, 600, 99);
    RUN_TESTp(dshot_test_bidir_early_stop, "e2", 6000, 300, 162);
    RUN_TEST(dshot_test_bidir_two_channels);
    RUN_TEST(dshot_test_pole_pairs);
}

GREATEST_MAIN_DEFS();

static void dshot_test_task(
    void *storage)
{
    static log_output_t log_output;

    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    log_register(&log_output, dshot_test_log_handler, NULL);
    model_time_simulate();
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
