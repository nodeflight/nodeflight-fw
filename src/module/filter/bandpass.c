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

/* Band-pass: half the difference of the input and of an all-pass, see allpass.h and docs/filters.md */

#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "module/filter/allpass.h"
#include "module/filter/bandpass_md.h"
#include "module/filter/filter_coef.h"
#include "module/filter/filter_input.h"

#include "integration/rtos.h"

#include <stddef.h>

typedef struct bandpass_fixed_s bandpass_fixed_t;
typedef struct bandpass_coef_s bandpass_coef_t;
typedef struct bandpass_apply_s bandpass_apply_t;

/* bandpass_f */
struct bandpass_fixed_s {
    sc_client_t client;
    const float *in;
    float frequency;
    float width;
    float coef[FILTER_COEF_ALLPASS_SIZE];
    allpass_start_t start;
    allpass_t filter;
    float out;
};

/* bandpass_coef_f */
struct bandpass_coef_s {
    sc_client_t client;
    filter_input_frequency_t frequency;
    float width;
    float coef[FILTER_COEF_ALLPASS_SIZE];
};

/* bandpass_apply_f */
struct bandpass_apply_s {
    sc_client_t client;
    const float *in;
    const float *coef;
    allpass_t filter;
    float out;
};

/* The filter is started */
static inline void bandpass_run(
    allpass_t *filter,
    const float coef[FILTER_COEF_ALLPASS_SIZE],
    float in,
    float *out)
{
    float all;

    if (allpass_run(filter, coef, in, &all)) {
        /* Halved before the difference, which could overflow */
        *out = 0.5f * in - 0.5f * all;
    }
}

static const char *bandpass_fixed_check(
    float period_sec,
    const void *storage)
{
    const bandpass_fixed_t *fixed = storage;
    const char *reason = filter_coef_check(fixed->frequency * period_sec, "Frequency too low", "Frequency too high");

    if (reason != NULL) {
        return reason;
    }
    return filter_coef_check(fixed->width * period_sec, "Width too low", "Width too high");
}

static void bandpass_fixed_sch_init(
    float period_sec,
    void *storage)
{
    bandpass_fixed_t *fixed = storage;

    filter_coef_allpass_center(fixed->frequency * period_sec, fixed->coef);
    filter_coef_allpass_width(fixed->width * period_sec, fixed->coef);
    fixed->start = allpass_get_start(fixed->coef);
}

static void bandpass_fixed_sch_run(
    void *storage)
{
    bandpass_fixed_t *fixed = storage;

    if (fixed->filter.state == ALLPASS_STATE_START) {
        allpass_start(&fixed->filter, &fixed->start, *fixed->in);
    }
    bandpass_run(&fixed->filter, fixed->coef, *fixed->in, &fixed->out);
}

MD_STORAGE(bandpass_bandpass_f, bandpass_fixed_t);

int bandpass_bandpass_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    bandpass_fixed_t *fixed = storage;

    if (!filter_input_check_const(args[BANDPASS_BANDPASS_F_ARG_FREQUENCY].const_float, "frequency") ||
        !filter_input_check_const(args[BANDPASS_BANDPASS_F_ARG_WIDTH].const_float, "width")) {
        return -1;
    }

    fixed->frequency = args[BANDPASS_BANDPASS_F_ARG_FREQUENCY].const_float;
    fixed->width = args[BANDPASS_BANDPASS_F_ARG_WIDTH].const_float;

    if (lk_register(md, name, &fixed->out) < 0 ||
        lk_request(args[BANDPASS_BANDPASS_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &fixed->in) < 0) {
        return -1;
    }

    sc_set_client_check(
        sc_register_client(
            args[BANDPASS_BANDPASS_F_ARG_SCHEDULE].sched,
            &fixed->client,
            bandpass_fixed_sch_init,
            bandpass_fixed_sch_run,
            fixed),
        bandpass_fixed_check);
    return 0;
}

static const char *bandpass_coef_check(
    float period_sec,
    const void *storage)
{
    const bandpass_coef_t *coef = storage;
    const char *reason = filter_coef_check(coef->frequency.min * period_sec, "Min too low", "Min too high");

    if (reason != NULL) {
        return reason;
    }
    return filter_coef_check(coef->width * period_sec, "Width too low", "Width too high");
}

/* The coefficients are valid before the first run, for a filter that runs before */
static void bandpass_coef_sch_init(
    float period_sec,
    void *storage)
{
    bandpass_coef_t *coef = storage;

    filter_input_frequency_init(&coef->frequency, period_sec);
    filter_coef_allpass_center(coef->frequency.min * period_sec, coef->coef);
    filter_coef_allpass_width(coef->width * period_sec, coef->coef);
}

static void bandpass_coef_sch_run(
    void *storage)
{
    bandpass_coef_t *coef = storage;

    filter_coef_allpass_center(filter_input_frequency_angle(&coef->frequency), coef->coef);
}

MD_STORAGE(bandpass_bandpass_coef_f, bandpass_coef_t);

int bandpass_bandpass_coef_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    bandpass_coef_t *coef = storage;

    if (!filter_input_check_const(args[BANDPASS_BANDPASS_COEF_F_ARG_WIDTH].const_float, "width")) {
        return -1;
    }
    coef->width = args[BANDPASS_BANDPASS_COEF_F_ARG_WIDTH].const_float;

    if (lk_register(md, name, coef->coef) < 0 || filter_input_frequency_request(
                                                     &coef->frequency,
                                                     args[BANDPASS_BANDPASS_COEF_F_ARG_FREQUENCY].name,
                                                     args[BANDPASS_BANDPASS_COEF_F_ARG_MIN].const_float) < 0) {
        return -1;
    }

    sc_set_client_check(
        sc_register_client(
            args[BANDPASS_BANDPASS_COEF_F_ARG_SCHEDULE].sched,
            &coef->client,
            bandpass_coef_sch_init,
            bandpass_coef_sch_run,
            coef),
        bandpass_coef_check);
    return 0;
}

static void bandpass_apply_sch_init(
    float period_sec,
    void *storage)
{
}

static void bandpass_apply_sch_run(
    void *storage)
{
    bandpass_apply_t *apply = storage;

    if (apply->filter.state == ALLPASS_STATE_START) {
        /* Once after the load: the coefficients are not known before */
        allpass_start_t start = allpass_get_start(apply->coef);

        allpass_start(&apply->filter, &start, *apply->in);
    }
    bandpass_run(&apply->filter, apply->coef, *apply->in, &apply->out);
}

MD_STORAGE(bandpass_bandpass_apply_f, bandpass_apply_t);

int bandpass_bandpass_apply_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    bandpass_apply_t *apply = storage;

    if (lk_register(md, name, &apply->out) < 0 ||
        lk_request(args[BANDPASS_BANDPASS_APPLY_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &apply->in) < 0 ||
        lk_request(
            args[BANDPASS_BANDPASS_APPLY_F_ARG_COEF].name,
            LK_TYPE_FLOAT_VECTOR(FILTER_COEF_ALLPASS_SIZE),
            (const void **) &apply->coef) < 0) {
        return -1;
    }

    sc_register_client(
        args[BANDPASS_BANDPASS_APPLY_F_ARG_SCHEDULE].sched,
        &apply->client,
        bandpass_apply_sch_init,
        bandpass_apply_sch_run,
        apply);
    return 0;
}
