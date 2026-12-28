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

/* Low-pass of first order: s += a (in - s), with a = 1 - exp(-w T). See docs/filters.md */

#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "module/filter/filter_coef.h"
#include "module/filter/filter_input.h"
#include "module/filter/first_order.h"
#include "module/filter/lowpass_md.h"

#include "integration/rtos.h"

#include <stddef.h>

typedef struct lowpass_fixed_s lowpass_fixed_t;
typedef struct lowpass_coef_s lowpass_coef_t;
typedef struct lowpass_apply_s lowpass_apply_t;

/* lowpass_f */
struct lowpass_fixed_s {
    const float *in;
    float cutoff;
    float coef;
    first_order_t filter;
    float out;
};

/* lowpass_coef_f */
struct lowpass_coef_s {
    filter_input_frequency_t frequency;
    float coef;
};

/* lowpass_apply_f */
struct lowpass_apply_s {
    const float *in;
    const float *coef;
    first_order_t filter;
    float out;
};

static inline void lowpass_run(
    first_order_t *filter,
    float coef,
    float in,
    float *out)
{
    float unused;

    first_order_run(filter, coef, in, out, &unused);
}

static const char *lowpass_fixed_check(
    float period_sec,
    const void *storage)
{
    const lowpass_fixed_t *fixed = storage;

    return filter_coef_check(fixed->cutoff * period_sec, "Cutoff too low", "Cutoff too high");
}

static void lowpass_fixed_sch_init(
    float period_sec,
    void *storage)
{
    lowpass_fixed_t *fixed = storage;

    fixed->coef = filter_coef_first_order(fixed->cutoff * period_sec);
}

static void lowpass_fixed_sch_run(
    void *storage)
{
    lowpass_fixed_t *fixed = storage;

    lowpass_run(&fixed->filter, fixed->coef, *fixed->in, &fixed->out);
}

int lowpass_lowpass_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    lowpass_fixed_t *fixed;

    if (!filter_input_check_const(args[LOWPASS_LOWPASS_F_ARG_CUTOFF].const_float, "cutoff")) {
        return -1;
    }

    /* rtos_malloc() zeroes it: the filter is in its start state */
    fixed = rtos_malloc(sizeof(lowpass_fixed_t));
    fixed->cutoff = args[LOWPASS_LOWPASS_F_ARG_CUTOFF].const_float;

    if (lk_register(md, name, &fixed->out) < 0 ||
        lk_request(args[LOWPASS_LOWPASS_F_ARG_IN].name, LK_TYPE_FLOAT, (void **) &fixed->in) < 0) {
        return -1;
    }

    sc_set_client_check(
        sc_register_client(
            args[LOWPASS_LOWPASS_F_ARG_SCHEDULE].sched, lowpass_fixed_sch_init, lowpass_fixed_sch_run, fixed),
        lowpass_fixed_check);
    return 0;
}

static const char *lowpass_coef_check(
    float period_sec,
    const void *storage)
{
    const lowpass_coef_t *coef = storage;

    return filter_coef_check(coef->frequency.min * period_sec, "Min too low", "Min too high");
}

/* The coefficients are valid before the first run, for a filter that runs before */
static void lowpass_coef_sch_init(
    float period_sec,
    void *storage)
{
    lowpass_coef_t *coef = storage;

    filter_input_frequency_init(&coef->frequency, period_sec);
    coef->coef = filter_coef_first_order(coef->frequency.min * period_sec);
}

static void lowpass_coef_sch_run(
    void *storage)
{
    lowpass_coef_t *coef = storage;

    coef->coef = filter_coef_first_order(filter_input_frequency_angle(&coef->frequency));
}

int lowpass_lowpass_coef_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    lowpass_coef_t *coef;

    coef = rtos_malloc(sizeof(lowpass_coef_t));

    if (lk_register(md, name, &coef->coef) < 0 || filter_input_frequency_request(
                                                      &coef->frequency,
                                                      args[LOWPASS_LOWPASS_COEF_F_ARG_CUTOFF].name,
                                                      args[LOWPASS_LOWPASS_COEF_F_ARG_MIN].const_float) < 0) {
        return -1;
    }

    sc_set_client_check(
        sc_register_client(
            args[LOWPASS_LOWPASS_COEF_F_ARG_SCHEDULE].sched, lowpass_coef_sch_init, lowpass_coef_sch_run, coef),
        lowpass_coef_check);
    return 0;
}

static void lowpass_apply_sch_init(
    float period_sec,
    void *storage)
{
}

static void lowpass_apply_sch_run(
    void *storage)
{
    lowpass_apply_t *apply = storage;

    lowpass_run(&apply->filter, *apply->coef, *apply->in, &apply->out);
}

int lowpass_lowpass_apply_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    /* rtos_malloc() zeroes it: the filter is in its start state */
    lowpass_apply_t *apply = rtos_malloc(sizeof(lowpass_apply_t));

    if (lk_register(md, name, &apply->out) < 0 ||
        lk_request(args[LOWPASS_LOWPASS_APPLY_F_ARG_IN].name, LK_TYPE_FLOAT, (void **) &apply->in) < 0 ||
        lk_request(args[LOWPASS_LOWPASS_APPLY_F_ARG_COEF].name, LK_TYPE_FLOAT, (void **) &apply->coef) < 0) {
        return -1;
    }

    sc_register_client(
        args[LOWPASS_LOWPASS_APPLY_F_ARG_SCHEDULE].sched, lowpass_apply_sch_init, lowpass_apply_sch_run, apply);
    return 0;
}
