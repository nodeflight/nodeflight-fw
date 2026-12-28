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
#include "module/math/arithmetic_md.h"

#include "integration/rtos.h"

#include <math.h>

typedef struct arith_s arith_t;
typedef struct arith_clamp_s arith_clamp_t;
typedef struct arith_map_s arith_map_t;

struct arith_s {
    float *in[2];
    float out;
};

struct arith_clamp_s {
    float *in;
    float *min;
    float *max;
    float out;
};

struct arith_map_s {
    float *in;
    float scale;
    float offset;
    /* The output interval, ordered: out_min > out_max is allowed */
    float lo;
    float hi;
    float out;
};

/* Common for all operations. Each has the arguments of add_f, up to its operand count: arith_init() reads them by the
 * indices of add_f, and a description that orders them otherwise fails here. */
_Static_assert(
    ARITHMETIC_ADD_F_ARG_B == ARITHMETIC_ADD_F_ARG_A + 1,
    "operands follow each other");
_Static_assert(
    ARITHMETIC_SUB_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_SUB_F_ARG_POS == ARITHMETIC_ADD_F_ARG_A && ARITHMETIC_SUB_F_ARG_NEG == ARITHMETIC_ADD_F_ARG_B,
    "sub_f args as add_f");
_Static_assert(
    ARITHMETIC_MUL_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_MUL_F_ARG_A == ARITHMETIC_ADD_F_ARG_A && ARITHMETIC_MUL_F_ARG_B == ARITHMETIC_ADD_F_ARG_B,
    "mul_f args as add_f");
_Static_assert(
    ARITHMETIC_DIV_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_DIV_F_ARG_NUM == ARITHMETIC_ADD_F_ARG_A && ARITHMETIC_DIV_F_ARG_DEN == ARITHMETIC_ADD_F_ARG_B,
    "div_f args as add_f");
_Static_assert(
    ARITHMETIC_NEG_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE && ARITHMETIC_NEG_F_ARG_IN == ARITHMETIC_ADD_F_ARG_A,
    "neg_f args as add_f");
_Static_assert(
    ARITHMETIC_MIN_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_MIN_F_ARG_A == ARITHMETIC_ADD_F_ARG_A && ARITHMETIC_MIN_F_ARG_B == ARITHMETIC_ADD_F_ARG_B,
    "min_f args as add_f");
_Static_assert(
    ARITHMETIC_MAX_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_MAX_F_ARG_A == ARITHMETIC_ADD_F_ARG_A && ARITHMETIC_MAX_F_ARG_B == ARITHMETIC_ADD_F_ARG_B,
    "max_f args as add_f");

static void arith_sch_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}
static int arith_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    sc_clinet_run_t op,
    int num_args)
{
    arith_t *arith;
    int i;

    arith = rtos_malloc(sizeof(arith_t));

    if (lk_register(md, name, &arith->out) < 0) {
        return -1;
    }
    for (i = 0; i < num_args; i++) {
        if (lk_request(args[ARITHMETIC_ADD_F_ARG_A + i].name, LK_TYPE_FLOAT, (void **) &arith->in[i]) < 0) {
            return -1;
        }
    }

    sc_register_client(args[ARITHMETIC_ADD_F_ARG_SCHEDULE].sched, arith_sch_init, op, arith);
    return 0;
}

/* Op: add */
static void arith_sch_run_add(
    void *storage)
{
    arith_t *a = storage;
    a->out = *a->in[0] + *a->in[1];
}
int arithmetic_add_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return arith_init(md, name, args, arith_sch_run_add, 2);
}

/* Op: sub */
static void arith_sch_run_sub(
    void *storage)
{
    arith_t *a = storage;
    a->out = *a->in[0] - *a->in[1];
}
int arithmetic_sub_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return arith_init(md, name, args, arith_sch_run_sub, 2);
}

/* Op: mul */
static void arith_sch_run_mul(
    void *storage)
{
    arith_t *a = storage;
    a->out = *a->in[0] * *a->in[1];
}
int arithmetic_mul_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return arith_init(md, name, args, arith_sch_run_mul, 2);
}

/* Op: div */
static void arith_sch_run_div(
    void *storage)
{
    arith_t *a = storage;
    a->out = *a->in[0] / *a->in[1];
}
int arithmetic_div_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return arith_init(md, name, args, arith_sch_run_div, 2);
}

/* Op negate */
static void arith_sch_run_neg(
    void *storage)
{
    arith_t *a = storage;
    a->out = -*a->in[0];
}
int arithmetic_neg_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return arith_init(md, name, args, arith_sch_run_neg, 1);
}

/* Op: min. A NaN fails both compares and stays visible at the output, where fminf() gives the other operand. Each input is
 * read once: a schedule of higher priority can write it between two reads */
static void arith_sch_run_min(
    void *storage)
{
    arith_t *m = storage;
    float a = *m->in[0];
    float b = *m->in[1];

    if (a < b) {
        m->out = a;
    } else if (b <= a) {
        m->out = b;
    } else {
        m->out = NAN;
    }
}
int arithmetic_min_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return arith_init(md, name, args, arith_sch_run_min, 2);
}

/* Op: max. NaN and inputs as in min */
static void arith_sch_run_max(
    void *storage)
{
    arith_t *m = storage;
    float a = *m->in[0];
    float b = *m->in[1];

    if (a > b) {
        m->out = a;
    } else if (b >= a) {
        m->out = b;
    } else {
        m->out = NAN;
    }
}
int arithmetic_max_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return arith_init(md, name, args, arith_sch_run_max, 2);
}

/* Op: clamp, as min_f(max_f(in, min), max). The upper limit comes last and wins over min > max: limits that a graph
 * calculates can cross by a rounding error, and that is no fault. The compares alone would drop a NaN at a limit. Each
 * input is read once, as in min. */
static void arith_sch_run_clamp(
    void *storage)
{
    arith_clamp_t *c = storage;
    float in = *c->in;
    float min = *c->min;
    float max = *c->max;

    if (isnan(in) || isnan(min) || isnan(max)) {
        c->out = NAN;
        return;
    }
    if (in < min) {
        in = min;
    }
    if (in > max) {
        in = max;
    }
    c->out = in;
}
int arithmetic_clamp_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    arith_clamp_t *c;

    c = rtos_malloc(sizeof(arith_clamp_t));

    if (lk_register(md, name, &c->out) < 0) {
        return -1;
    }
    if (lk_request(args[ARITHMETIC_CLAMP_F_ARG_IN].name, LK_TYPE_FLOAT, (void **) &c->in) < 0 ||
        lk_request(args[ARITHMETIC_CLAMP_F_ARG_MIN].name, LK_TYPE_FLOAT, (void **) &c->min) < 0 ||
        lk_request(args[ARITHMETIC_CLAMP_F_ARG_MAX].name, LK_TYPE_FLOAT, (void **) &c->max) < 0) {
        return -1;
    }

    sc_register_client(args[ARITHMETIC_CLAMP_F_ARG_SCHEDULE].sched, arith_sch_init, arith_sch_run_clamp, c);
    return 0;
}

/* Op: range map. The scale and the offset come from the arguments at init, so a run is one multiply-add and two
 * compares. The first compare is negated: a NaN fails it and gives lo, where a plain `y < lo` would pass the NaN on to
 * the output. */
static void arith_sch_run_map(
    void *storage)
{
    arith_map_t *m = storage;
    float y = *m->in * m->scale + m->offset;

    if (!(y >= m->lo)) {
        y = m->lo;
    } else if (y > m->hi) {
        y = m->hi;
    }
    m->out = y;
}
int arithmetic_map_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    arith_map_t *m;
    float in_min = args[ARITHMETIC_MAP_F_ARG_IN_MIN].const_float;
    float in_max = args[ARITHMETIC_MAP_F_ARG_IN_MAX].const_float;
    float out_min = args[ARITHMETIC_MAP_F_ARG_OUT_MIN].const_float;
    float out_max = args[ARITHMETIC_MAP_F_ARG_OUT_MAX].const_float;

    if (in_min == in_max) {
        cf_error("Empty input range");
        return -1;
    }

    m = rtos_malloc(sizeof(arith_map_t));
    m->scale = (out_max - out_min) / (in_max - in_min);
    m->offset = out_min - in_min * m->scale;
    m->lo = out_min < out_max ? out_min : out_max;
    m->hi = out_min < out_max ? out_max : out_min;

    if (lk_register(md, name, &m->out) < 0) {
        return -1;
    }
    if (lk_request(args[ARITHMETIC_MAP_F_ARG_IN].name, LK_TYPE_FLOAT, (void **) &m->in) < 0) {
        return -1;
    }

    sc_register_client(args[ARITHMETIC_MAP_F_ARG_SCHEDULE].sched, arith_sch_init, arith_sch_run_map, m);
    return 0;
}
