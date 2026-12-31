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

#include "core/scheduler.h"
#include "core/module.h"
#include "core/link.h"
#include "core/config.h"
#include "fundamentals/filter/filter_coef.h"
#include "fundamentals/math/calculus_md.h"
#include "fundamentals/math/derivative.h"
#include "fundamentals/math/integral.h"
#include "fundamentals/math/limit.h"

#include "integration/rtos.h"

#include <float.h>
#include <math.h>

/* The largest step of int_wrap_f in intervals, 2^24 */
#define CALCULUS_WRAP_STEP_MAX 16777216.0f

typedef struct integrate_s integrate_t;
typedef struct integrate_wrap_s integrate_wrap_t;
typedef struct integrate_limit_s integrate_limit_t;
typedef struct derivative_client_s derivative_client_t;

struct integrate_s {
    const float *in;
    integral_t integral;
    float period_sec;
};

struct integrate_wrap_s {
    const float *in;
    integral_t integral;
    float period_sec;
    float min;
    float max;
};

struct integrate_limit_s {
    const float *in;
    const bool *reset;
    /* NULL if left out: the sum is 0 during a reset */
    const float *start;
    const float *min;
    const float *max;
    float period_sec;
    /* Always finite, where out shows a NaN at a limit or at start */
    integral_t integral;
    float out;
};

struct derivative_client_s {
    const float *in;
    float cutoff;
    float out;
    derivative_t der;
};

/* Common for all binary operations */

static void integrate_sch_init(
    float period_sec,
    void *storage)
{
    integrate_t *integrate = storage;
    integrate->period_sec = period_sec;
}
/* A sum that is not finite would stay so in all later runs: a step that leads to one is skipped */
static void integrate_sch_run(
    void *storage)
{
    integrate_t *integrate = storage;
    integral_t next = integrate->integral;

    integral_add(&next, integrate->period_sec * *integrate->in);
    if (fabsf(next.sum) <= FLT_MAX) {
        integrate->integral = next;
    }
}
MD_STORAGE(calculus_int_f, integrate_t);

int calculus_int_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    integrate_t *integrate = storage;

    if (lk_register(md, name, &integrate->integral.sum) < 0) {
        return -1;
    }
    if (lk_request(args[CALCULUS_INT_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &integrate->in) < 0) {
        return -1;
    }

    return sc_register_client(
        args[CALCULUS_INT_F_ARG_SCHEDULE].sched, integrate_sch_init, integrate_sch_run, integrate);
}

/* The sum stays in [min, max), so its rounding step is bounded by half an ulp of max: a phase from int_f grows without
 * bound, and its output rounds by up to half an ulp of the sum, about 0.001 rad near 22600 rad. A step that makes the
 * sum NaN, infinite or overflow holds the sum, and so does one of more than CALCULUS_WRAP_STEP_MAX intervals: a float
 * of that size has no digits for the position in the interval, and the time of fmodf grows with the quotient. */
static void integrate_wrap_sch_init(
    float period_sec,
    void *storage)
{
    integrate_wrap_t *w = storage;
    w->period_sec = period_sec;
}
static void integrate_wrap_sch_run(
    void *storage)
{
    integrate_wrap_t *w = storage;
    integral_t next = w->integral;
    float step = w->period_sec * *w->in;
    float y;

    integral_add(&next, step);
    y = next.sum;
    if (!(fabsf(y) <= FLT_MAX)) {
        return;
    }
    if (y >= w->max || y < w->min) {
        float range = w->max - w->min;

        if (fabsf(step) > CALCULUS_WRAP_STEP_MAX * range) {
            return;
        }
        /* fmodf is exact and keeps the sign of its first argument; the sum of min and a small negative remainder, or of
         * the remainder and range, can round up to max */
        y = w->min + fmodf(y - w->min, range);
        if (y < w->min) {
            y += range;
        }
        if (!(y < w->max)) {
            y = w->min;
        }
        /* The lost part goes along. One that leads out of the interval is dropped: the sum would wrap back without a
         * step */
        next.sum = y;
        integral_add(&next, 0.0f);
        if (!(next.sum >= w->min && next.sum < w->max)) {
            integral_set(&next, y);
        }
    }
    w->integral = next;
}
MD_STORAGE(calculus_int_wrap_f, integrate_wrap_t);

int calculus_int_wrap_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    integrate_wrap_t *w = storage;
    float min = args[CALCULUS_INT_WRAP_F_ARG_MIN].const_float;
    float max = args[CALCULUS_INT_WRAP_F_ARG_MAX].const_float;

    /* The negated compares reject a NaN; a range that overflows would give an infinite remainder */
    if (!(max > min) || !(fabsf(min) <= FLT_MAX) || !(fabsf(max) <= FLT_MAX) || !(max - min <= FLT_MAX)) {
        cf_error("Bad wrap range");
        return -1;
    }

    w->min = min;
    w->max = max;
    integral_set(&w->integral, (min <= 0.0f && 0.0f < max) ? 0.0f : min);

    if (lk_register(md, name, &w->integral.sum) < 0) {
        return -1;
    }
    if (lk_request(args[CALCULUS_INT_WRAP_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &w->in) < 0) {
        return -1;
    }

    return sc_register_client(
        args[CALCULUS_INT_WRAP_F_ARG_SCHEDULE].sched, integrate_wrap_sch_init, integrate_wrap_sch_run, w);
}

static void integrate_limit_sch_init(
    float period_sec,
    void *storage)
{
    integrate_limit_t *l = storage;
    l->period_sec = period_sec;
}
/* The limits apply in each run, also without a step, so the output follows limits that move. A sum that is not finite
 * would stay so in all later runs; the output shows it, and the sum keeps its last value. */
static void integrate_limit_sch_run(
    void *storage)
{
    integrate_limit_t *l = storage;
    integral_t next = l->integral;
    float y;

    if (*l->reset) {
        integral_set(&next, l->start != NULL ? *l->start : 0.0f);
    } else {
        float in = *l->in;

        if (isfinite(in)) {
            integral_add(&next, l->period_sec * in);
        }
    }
    y = limit_apply(next.sum, *l->min, *l->max);
    if (isfinite(y)) {
        /* At a limit, the sum is the limit, with nothing lost */
        if (y != next.sum) {
            integral_set(&next, y);
        }
        l->integral = next;
    }
    l->out = y;
}
MD_STORAGE(calculus_int_limit_f, integrate_limit_t);

int calculus_int_limit_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    integrate_limit_t *l = storage;

    if (lk_register(md, name, &l->out) < 0) {
        return -1;
    }
    if (lk_request(args[CALCULUS_INT_LIMIT_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &l->in) < 0 ||
        lk_request(args[CALCULUS_INT_LIMIT_F_ARG_RESET].name, LK_TYPE_BOOL, (const void **) &l->reset) < 0 ||
        lk_request(args[CALCULUS_INT_LIMIT_F_ARG_MIN].name, LK_TYPE_FLOAT, (const void **) &l->min) < 0 ||
        lk_request(args[CALCULUS_INT_LIMIT_F_ARG_MAX].name, LK_TYPE_FLOAT, (const void **) &l->max) < 0) {
        return -1;
    }
    if (args[CALCULUS_INT_LIMIT_F_ARG_START].name != NULL &&
        lk_request(args[CALCULUS_INT_LIMIT_F_ARG_START].name, LK_TYPE_FLOAT, (const void **) &l->start) < 0) {
        return -1;
    }

    return sc_register_client(
        args[CALCULUS_INT_LIMIT_F_ARG_SCHEDULE].sched, integrate_limit_sch_init, integrate_limit_sch_run, l);
}

static const char *derivative_check(
    float period_sec,
    const void *storage)
{
    const derivative_client_t *d = storage;

    return filter_coef_check(d->cutoff * period_sec, "Cutoff too low", "Cutoff too high");
}

static void derivative_sch_init(
    float period_sec,
    void *storage)
{
    derivative_client_t *d = storage;

    derivative_init(&d->der, period_sec, d->cutoff);
}
static void derivative_sch_run(
    void *storage)
{
    derivative_client_t *d = storage;

    d->out = derivative_run(&d->der, *d->in, d->out);
}
MD_STORAGE(calculus_der_f, derivative_client_t);

int calculus_der_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    derivative_client_t *d = storage;
    float cutoff = args[CALCULUS_DER_F_ARG_CUTOFF].const_float;

    /* The negated compares reject a NaN */
    if (!(cutoff > 0.0f) || !(cutoff <= FLT_MAX)) {
        cf_error("Bad cutoff, need > 0");
        return -1;
    }

    d->cutoff = cutoff;

    if (lk_register(md, name, &d->out) < 0) {
        return -1;
    }
    if (lk_request(args[CALCULUS_DER_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &d->in) < 0) {
        return -1;
    }

    return sc_register_checked_client(
        args[CALCULUS_DER_F_ARG_SCHEDULE].sched, derivative_sch_init, derivative_sch_run, derivative_check, d);
}
