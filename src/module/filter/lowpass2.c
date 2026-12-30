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

/* Low-pass of second order. See docs/filters.md */

#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "module/filter/filter_coef.h"
#include "module/filter/filter_input.h"
#include "module/filter/lowpass2_md.h"

#include "integration/rtos.h"

#include <stddef.h>

typedef struct lowpass2_s lowpass2_t;
typedef struct lowpass2_fixed_s lowpass2_fixed_t;
typedef struct lowpass2_coef_s lowpass2_coef_t;
typedef struct lowpass2_apply_s lowpass2_apply_t;

typedef enum lowpass2_state_e {
    /* No finite value yet */
    LOWPASS2_STATE_START = 0,
    LOWPASS2_STATE_RUN
} lowpass2_state_t;

struct lowpass2_s {
    lowpass2_state_t state;
    union {
        /* LOWPASS2_STATE_RUN */
        struct {
            float s1;
            float s2;
        } run;
    } u;
};

/* lowpass2_f */
struct lowpass2_fixed_s {
    sc_client_t client;
    const float *in;
    float cutoff;
    float coef[FILTER_COEF_LOWPASS2_SIZE];
    lowpass2_t filter;
    float out;
};

/* lowpass2_coef_f */
struct lowpass2_coef_s {
    sc_client_t client;
    filter_input_frequency_t frequency;
    float coef[FILTER_COEF_LOWPASS2_SIZE];
};

/* lowpass2_apply_f */
struct lowpass2_apply_s {
    sc_client_t client;
    const float *in;
    const float *coef;
    lowpass2_t filter;
    float out;
};

/* The state variable filter, solved by the trapezoidal rule. It keeps its precision at low frequencies, where the usual
 * biquad loses it */
static inline void lowpass2_run(
    lowpass2_t *filter,
    const float coef[FILTER_COEF_LOWPASS2_SIZE],
    float in,
    float *out)
{
    float s1 = 0.0f;
    float s2 = in;
    float v1;
    float v2;
    float v3;

    if (filter->state == LOWPASS2_STATE_RUN) {
        s1 = filter->u.run.s1;
        s2 = filter->u.run.s2;
    }
    v3 = in - s2;
    v1 = coef[0] * s1 + coef[1] * v3;
    v2 = s2 + coef[1] * s1 + coef[2] * v3;
    s1 = 2.0f * v1 - s1;
    s2 = 2.0f * v2 - s2;
    /* An infinity or a NaN would stay in the state for ever. Also catches an overflow */
    if (!filter_input_is_finite(s1) || !filter_input_is_finite(s2)) {
        return;
    }
    filter->state = LOWPASS2_STATE_RUN;
    filter->u.run.s1 = s1;
    filter->u.run.s2 = s2;
    *out = v2;
}

static const char *lowpass2_fixed_check(
    float period_sec,
    const void *storage)
{
    const lowpass2_fixed_t *fixed = storage;

    return filter_coef_check(fixed->cutoff * period_sec, "Cutoff too low", "Cutoff too high");
}

static void lowpass2_fixed_sch_init(
    float period_sec,
    void *storage)
{
    lowpass2_fixed_t *fixed = storage;

    filter_coef_lowpass2(fixed->cutoff * period_sec, fixed->coef);
}

static void lowpass2_fixed_sch_run(
    void *storage)
{
    lowpass2_fixed_t *fixed = storage;

    lowpass2_run(&fixed->filter, fixed->coef, *fixed->in, &fixed->out);
}

MD_STORAGE(lowpass2_lowpass2_f, lowpass2_fixed_t);

int lowpass2_lowpass2_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    lowpass2_fixed_t *fixed = storage;

    if (!filter_input_check_const(args[LOWPASS2_LOWPASS2_F_ARG_CUTOFF].const_float, "cutoff")) {
        return -1;
    }

    fixed->cutoff = args[LOWPASS2_LOWPASS2_F_ARG_CUTOFF].const_float;

    if (lk_register(md, name, &fixed->out) < 0 ||
        lk_request(args[LOWPASS2_LOWPASS2_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &fixed->in) < 0) {
        return -1;
    }

    sc_set_client_check(
        sc_register_client(
            args[LOWPASS2_LOWPASS2_F_ARG_SCHEDULE].sched,
            &fixed->client,
            lowpass2_fixed_sch_init,
            lowpass2_fixed_sch_run,
            fixed),
        lowpass2_fixed_check);
    return 0;
}

static const char *lowpass2_coef_check(
    float period_sec,
    const void *storage)
{
    const lowpass2_coef_t *coef = storage;

    return filter_coef_check(coef->frequency.min * period_sec, "Min too low", "Min too high");
}

/* The coefficients are valid before the first run, for a filter that runs before */
static void lowpass2_coef_sch_init(
    float period_sec,
    void *storage)
{
    lowpass2_coef_t *coef = storage;

    filter_input_frequency_init(&coef->frequency, period_sec);
    filter_coef_lowpass2(coef->frequency.min * period_sec, coef->coef);
}

static void lowpass2_coef_sch_run(
    void *storage)
{
    lowpass2_coef_t *coef = storage;

    filter_coef_lowpass2(filter_input_frequency_angle(&coef->frequency), coef->coef);
}

MD_STORAGE(lowpass2_lowpass2_coef_f, lowpass2_coef_t);

int lowpass2_lowpass2_coef_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    lowpass2_coef_t *coef = storage;

    if (lk_register(md, name, coef->coef) < 0 || filter_input_frequency_request(
                                                     &coef->frequency,
                                                     args[LOWPASS2_LOWPASS2_COEF_F_ARG_CUTOFF].name,
                                                     args[LOWPASS2_LOWPASS2_COEF_F_ARG_MIN].const_float) < 0) {
        return -1;
    }

    sc_set_client_check(
        sc_register_client(
            args[LOWPASS2_LOWPASS2_COEF_F_ARG_SCHEDULE].sched,
            &coef->client,
            lowpass2_coef_sch_init,
            lowpass2_coef_sch_run,
            coef),
        lowpass2_coef_check);
    return 0;
}

static void lowpass2_apply_sch_init(
    float period_sec,
    void *storage)
{
}

static void lowpass2_apply_sch_run(
    void *storage)
{
    lowpass2_apply_t *apply = storage;

    lowpass2_run(&apply->filter, apply->coef, *apply->in, &apply->out);
}

MD_STORAGE(lowpass2_lowpass2_apply_f, lowpass2_apply_t);

int lowpass2_lowpass2_apply_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    lowpass2_apply_t *apply = storage;

    if (lk_register(md, name, &apply->out) < 0 ||
        lk_request(args[LOWPASS2_LOWPASS2_APPLY_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &apply->in) < 0 ||
        lk_request(
            args[LOWPASS2_LOWPASS2_APPLY_F_ARG_COEF].name,
            LK_TYPE_FLOAT_VECTOR(FILTER_COEF_LOWPASS2_SIZE),
            (const void **) &apply->coef) < 0) {
        return -1;
    }

    sc_register_client(
        args[LOWPASS2_LOWPASS2_APPLY_F_ARG_SCHEDULE].sched,
        &apply->client,
        lowpass2_apply_sch_init,
        lowpass2_apply_sch_run,
        apply);
    return 0;
}
