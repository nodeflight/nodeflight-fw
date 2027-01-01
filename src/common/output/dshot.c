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

#include "core/module.h"
#include "core/peripheral.h"
#include "core/config.h"
#include "core/fault_monitor.h"
#include "core/interface_types.h"
#include "core/scheduler.h"
#include "core/link.h"
#include "core/log.h"
#include "core/model_time.h"
#include "lib/arming.h"
#include "common/output/dshot_frame.h"
#include "common/output/dshot_md.h"

#include "integration/rtos.h"

#include <math.h>

/* Bit times of low line after the bits, so that frames never join */
#define DSHOT_PAUSE_BITS 3
#define DSHOT_BURST_BITS (DSHOT_FRAME_BITS + DSHOT_PAUSE_BITS)

/* Time from the send() of a frame to the end of its answer in dshot_bidir. The driver starts the first bit up to 2 bit
 * times after the call. The ESC starts to answer about 30 us after the frame, here with 5 us more, and its 21 bits take
 * 17 bit times of a frame, or 20 if they are 16 % longer, the limit of dshot_frame_decode_answer() */
#define DSHOT_BIDIR_START_BITS  2
#define DSHOT_BIDIR_DELAY_US    35
#define DSHOT_BIDIR_ANSWER_BITS 20

/* Stop frames from the first run on, whatever the permit says: an ESC arms on them. AM32 (c2e7fd7) needs them for 1 s
 * (main.c, tenKhzRoutine()) and does not listen during its start tune of 0.6 s (sounds.c, playStartupTune()). The rest
 * is for its boot loader and longer tunes. An ESC that is not armed by then ignores the throttle. */
#define DSHOT_START_MS 3000

typedef struct dshot_s dshot_t;
typedef struct dshot_bidir_s dshot_bidir_t;

typedef enum dshot_state_e {
    /* Before the first run */
    DSHOT_STATE_READY = 0,
    /* For DSHOT_START_MS: only stop is sent */
    DSHOT_STATE_START,
    /* The permit decides */
    DSHOT_STATE_RUN,
    /* After a pause of the schedule: only stop is sent until the permit has been invalid once */
    DSHOT_STATE_PAUSED
} dshot_state_t;

/* The part that both modules have */
struct dshot_s {
    if_pwm_handle_t pwm;
    uint32_t bit_rate;
    /* Of a pulse, in ticks: read once, since a run makes as few calls to the driver as possible */
    uint32_t period_ticks;
    /* A frame goes out on one of so many runs, 1 unless the schedule is faster than the frames */
    uint32_t frame_runs;
    /* Runs to drop before the next frame */
    uint32_t drop_runs;
    /* Once at the start in a schedule that is too fast, not for each dropped frame */
    fault_monitor_t *fault_rate;
    dshot_state_t state;
    union {
        /* DSHOT_STATE_START */
        struct {
            model_time_t since;
        } start;
        /* DSHOT_STATE_RUN */
        struct {
            model_time_t last;
        } run;
    } u;

    const float *throttle;
    const arming_permit_t *armed;
};

struct dshot_bidir_s {
    dshot_t dshot;
    /* After the last frame was sent; valid after DSHOT_STATE_READY */
    model_time_t sent;
    /* From the electrical speed to that of the motor */
    float speed_scale;

    float speed;
    bool valid;
};

static void dshot_sched_init(
    float period_sec,
    void *storage);

static void dshot_sched_run(void *storage);

static void dshot_bidir_sched_init(
    float period_sec,
    void *storage);

static void dshot_bidir_sched_run(void *storage);

/**
 * Converts the argument rate to bits per second, or 0 after reporting an error
 */
static uint32_t dshot_get_bit_rate(
    int32_t rate)
{
    if (rate != 300 && rate != 600) {
        cf_error("Rate %ld, need 300 or 600", (long) rate);
        return 0;
    }
    return rate * 1000;
}

static int dshot_setup(
    dshot_t *dshot,
    const char *name,
    if_pwm_handle_t pwm,
    uint32_t bit_rate,
    const char *throttle,
    const char *armed)
{
    dshot->pwm = pwm;
    dshot->bit_rate = bit_rate;
    dshot->period_ticks = if_pwm_get_period_ticks(pwm);
    dshot->frame_runs = 1;
    dshot->drop_runs = 0;
    dshot->state = DSHOT_STATE_READY;

    if (lk_request(throttle, LK_TYPE_FLOAT, (const void **) &dshot->throttle) < 0 ||
        lk_request(armed, LK_TYPE_ARMING, (const void **) &dshot->armed) < 0) {
        return -1;
    }
    dshot->fault_rate = fault_monitor_register("dshot.rate", name);
    return dshot->fault_rate != NULL ? 0 : -1;
}

MD_STORAGE(dshot, dshot_t);

int dshot_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    dshot_t *dshot = storage;
    if_pwm_handle_t pwm = IF_PWM(args[DSHOT_ARG_PWM].iface);
    uint32_t bit_rate = dshot_get_bit_rate(args[DSHOT_ARG_RATE].const_int);

    if (bit_rate == 0) {
        return -1;
    }
    if (if_pwm_configure(
            pwm,
            &(const if_pwm_cf_t) {
                .mode = PWM_MODE_BURST,
                .u.burst =
                    {
                        .frequency_hz = bit_rate,
                        .pulses_count = DSHOT_BURST_BITS,
                    },
            }) != 0) {
        cf_error("PWM: need pin, DMA, same rate");
        return -1;
    }

    if (dshot_setup(dshot, name, pwm, bit_rate, args[DSHOT_ARG_THROTTLE].name, args[DSHOT_ARG_ARMED].name) < 0) {
        return -1;
    }

    return sc_register_client(args[DSHOT_ARG_SCHEDULE].sched, dshot_sched_init, dshot_sched_run, dshot);
}

MD_STORAGE(dshot_dshot_bidir, dshot_bidir_t);

int dshot_dshot_bidir_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    dshot_bidir_t *bidir = storage;
    if_pwm_handle_t pwm = IF_PWM(args[DSHOT_DSHOT_BIDIR_ARG_PWM].iface);
    uint32_t bit_rate = dshot_get_bit_rate(args[DSHOT_DSHOT_BIDIR_ARG_RATE].const_int);
    int32_t pole_pairs = args[DSHOT_DSHOT_BIDIR_ARG_POLE_PAIRS].const_int;

    if (bit_rate == 0) {
        return -1;
    }
    if (pole_pairs < 1) {
        cf_error("Pole pairs %ld, need 1 or more", (long) pole_pairs);
        return -1;
    }
    if (if_pwm_configure(
            pwm,
            &(const if_pwm_cf_t) {
                .mode = PWM_MODE_BURST_CAPTURE,
                .u.burst_capture =
                    {
                        .burst =
                            {
                                .frequency_hz = bit_rate,
                                .pulses_count = DSHOT_FRAME_BITS,
                            },
                        .widths_count = DSHOT_FRAME_ANSWER_BITS,
                    },
            }) != 0) {
        cf_error("PWM: need capture, pin, DMA, same rate");
        return -1;
    }

    bidir->speed_scale = 1.0f / (float) pole_pairs;
    bidir->speed = 0.0f;
    bidir->valid = false;
    if (lk_register(md, name, &bidir->speed, &bidir->valid) < 0) {
        return -1;
    }
    if (dshot_setup(
            &bidir->dshot,
            name,
            pwm,
            bit_rate,
            args[DSHOT_DSHOT_BIDIR_ARG_THROTTLE].name,
            args[DSHOT_DSHOT_BIDIR_ARG_ARMED].name) < 0) {
        return -1;
    }

    return sc_register_client(
        args[DSHOT_DSHOT_BIDIR_ARG_SCHEDULE].sched, dshot_bidir_sched_init, dshot_bidir_sched_run, bidir);
}

/**
 * Sets the runs that have a frame, so that each frame has the time frame_sec
 *
 * The runs are counted, not timed: the driver does not wait for an answer, and a burst on one channel of a timer ends
 * the capture of the others. Modules that share the timer and the schedule count alike and send in the same runs.
 */
static void dshot_start(
    dshot_t *dshot,
    float period_sec,
    float frame_sec)
{
    if (period_sec < frame_sec) {
        dshot->frame_runs = (uint32_t) ceilf(frame_sec / period_sec);
        fault_monitor_report(dshot->fault_rate);
        log_println("[dshot error]: Schedule faster than frames, sends 1 of %lu", (unsigned long) dshot->frame_runs);
    }
}

/**
 * Returns whether this run has a frame. A run without one changes nothing else: neither the start time nor the permit
 * depends on it
 */
static bool dshot_is_due(
    dshot_t *dshot)
{
    if (dshot->drop_runs > 0) {
        dshot->drop_runs--;
        return false;
    }
    dshot->drop_runs = dshot->frame_runs - 1;
    return true;
}

/**
 * Returns the value to send in this run: a stop without a valid permit
 *
 * An ESC stops its motor when the frames end. If the schedule pauses for as long as a permit lives while the gate runs
 * on, the permit is still valid at the next frame, and the motor would start again without a new sequence. So the
 * permit has to be invalid once first: with an arming_gate, this takes a disarm.
 */
static uint16_t dshot_get_value(
    dshot_t *dshot)
{
    model_time_t now = model_time_now();

    if (dshot->state == DSHOT_STATE_READY) {
        dshot->state = DSHOT_STATE_START;
        dshot->u.start.since = now;
    }
    if (dshot->state == DSHOT_STATE_START) {
        if (model_time_elapsed_us(now, dshot->u.start.since) < DSHOT_START_MS * 1000) {
            return DSHOT_FRAME_STOP;
        }
        /* No pause counts before: there was no throttle that could come back */
        dshot->state = DSHOT_STATE_RUN;
        dshot->u.run.last = now;
    }
    if (dshot->state == DSHOT_STATE_RUN && model_time_elapsed_us(now, dshot->u.run.last) >= ARMING_LIFETIME_MS * 1000) {
        dshot->state = DSHOT_STATE_PAUSED;
    }
    if (!arming_is_valid(dshot->armed)) {
        dshot->state = DSHOT_STATE_RUN;
        dshot->u.run.last = now;
        return DSHOT_FRAME_STOP;
    }
    if (dshot->state == DSHOT_STATE_PAUSED) {
        return DSHOT_FRAME_STOP;
    }
    dshot->u.run.last = now;
    return dshot_frame_throttle(*dshot->throttle);
}

static void dshot_sched_init(
    float period_sec,
    void *storage)
{
    dshot_t *dshot = storage;

    dshot_start(dshot, period_sec, DSHOT_BURST_BITS / (float) dshot->bit_rate);
}

static void dshot_sched_run(
    void *storage)
{
    dshot_t *dshot = storage;
    uint32_t widths[DSHOT_BURST_BITS];
    int i;

    if (!dshot_is_due(dshot)) {
        return;
    }

    dshot_frame_get_widths(dshot_frame_encode(dshot_get_value(dshot)), widths, dshot->period_ticks);
    for (i = DSHOT_FRAME_BITS; i < DSHOT_BURST_BITS; i++) {
        widths[i] = 0;
    }

    /* Two runs closer than a frame, by jitter of the schedule: the later one sends nothing, the next one follows */
    if_pwm_send(dshot->pwm, widths, DSHOT_BURST_BITS);
}

/**
 * Returns the time from the send() of a frame until the line is free again, with the longest answer
 */
static uint32_t dshot_bidir_get_frame_us(
    const dshot_t *dshot)
{
    const uint32_t bits = DSHOT_BIDIR_START_BITS + DSHOT_FRAME_BITS + DSHOT_BIDIR_ANSWER_BITS;

    /* Rounded up */
    return (bits * 1000000 + dshot->bit_rate - 1) / dshot->bit_rate + DSHOT_BIDIR_DELAY_US;
}

static void dshot_bidir_sched_init(
    float period_sec,
    void *storage)
{
    dshot_bidir_t *bidir = storage;

    dshot_start(&bidir->dshot, period_sec, (float) dshot_bidir_get_frame_us(&bidir->dshot) * 1e-6f);
}

static void dshot_bidir_sched_run(
    void *storage)
{
    dshot_bidir_t *bidir = storage;
    dshot_t *dshot = &bidir->dshot;
    if_pwm_handle_t pwm = dshot->pwm;
    uint32_t received[DSHOT_FRAME_ANSWER_BITS];
    uint32_t widths[DSHOT_FRAME_BITS];
    uint16_t answer;
    float speed;
    bool early;
    bool answered;
    bool valid;
    int count;

    if (!dshot_is_due(dshot)) {
        return;
    }

    early = dshot->state != DSHOT_STATE_READY &&
            model_time_elapsed_us(model_time_now(), bidir->sent) < dshot_bidir_get_frame_us(dshot);

    /* The answer to the previous frame; the next burst drops it */
    count = if_pwm_receive(pwm, received, DSHOT_FRAME_ANSWER_BITS);
    answered = dshot_frame_decode_answer(received, count, dshot->period_ticks, &answer);
    valid = answered && dshot_frame_get_speed(answer, &speed);
    /* One store for each output: a schedule of higher priority may read them at any time, and must not see the
     * electrical speed */
    if (valid) {
        bidir->speed = speed * bidir->speed_scale;
    }
    bidir->valid = valid;

    /* Two runs close together, by jitter of the schedule: the ESC may still drive the line, unless its answer is
     * complete. The time of the last frame stays, so the first run after the limit sends again. */
    if (early && !answered) {
        return;
    }

    dshot_frame_get_widths(dshot_frame_encode_bidirectional(dshot_get_value(dshot)), widths, dshot->period_ticks);
    if (if_pwm_send(pwm, widths, DSHOT_FRAME_BITS) == 0) {
        /* After the call: a preemption before it would make the next interval look longer than it is */
        bidir->sent = model_time_now();
    }
}
