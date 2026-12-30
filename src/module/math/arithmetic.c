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
#include "module/math/limit.h"

#include "integration/rtos.h"

#include <math.h>

typedef struct arith_s arith_t;
typedef struct arith_add_s arith_add_t;
typedef struct arith_clamp_s arith_clamp_t;
typedef struct arith_map_s arith_map_t;

struct arith_s {
    sc_client_t client;
    const float *in[2];
    float out;
};

struct arith_add_s {
    sc_client_t client;
    const md_list_t *in;
    float out;
};

struct arith_clamp_s {
    sc_client_t client;
    const float *in;
    const float *min;
    const float *max;
    float out;
};

struct arith_map_s {
    sc_client_t client;
    const float *in;
    float scale;
    float offset;
    /* The output interval, ordered: out_min > out_max is allowed */
    float lo;
    float hi;
    float out;
};

/* Common for the operations with one or two operands. Each has the arguments of sub_f, up to its operand count:
 * arith_init() reads them by the indices of sub_f, and a description that orders them otherwise fails here. */
_Static_assert(
    ARITHMETIC_SUB_F_ARG_NEG == ARITHMETIC_SUB_F_ARG_POS + 1,
    "operands follow each other");
_Static_assert(
    ARITHMETIC_MUL_F_ARG_SCHEDULE == ARITHMETIC_SUB_F_ARG_SCHEDULE &&
        ARITHMETIC_MUL_F_ARG_A == ARITHMETIC_SUB_F_ARG_POS && ARITHMETIC_MUL_F_ARG_B == ARITHMETIC_SUB_F_ARG_NEG,
    "mul_f args as sub_f");
_Static_assert(
    ARITHMETIC_DIV_F_ARG_SCHEDULE == ARITHMETIC_SUB_F_ARG_SCHEDULE &&
        ARITHMETIC_DIV_F_ARG_NUM == ARITHMETIC_SUB_F_ARG_POS && ARITHMETIC_DIV_F_ARG_DEN == ARITHMETIC_SUB_F_ARG_NEG,
    "div_f args as sub_f");
_Static_assert(
    ARITHMETIC_NEG_F_ARG_SCHEDULE == ARITHMETIC_SUB_F_ARG_SCHEDULE &&
        ARITHMETIC_NEG_F_ARG_IN == ARITHMETIC_SUB_F_ARG_POS,
    "neg_f args as sub_f");
_Static_assert(
    ARITHMETIC_MIN_F_ARG_SCHEDULE == ARITHMETIC_SUB_F_ARG_SCHEDULE &&
        ARITHMETIC_MIN_F_ARG_A == ARITHMETIC_SUB_F_ARG_POS && ARITHMETIC_MIN_F_ARG_B == ARITHMETIC_SUB_F_ARG_NEG,
    "min_f args as sub_f");
_Static_assert(
    ARITHMETIC_MAX_F_ARG_SCHEDULE == ARITHMETIC_SUB_F_ARG_SCHEDULE &&
        ARITHMETIC_MAX_F_ARG_A == ARITHMETIC_SUB_F_ARG_POS && ARITHMETIC_MAX_F_ARG_B == ARITHMETIC_SUB_F_ARG_NEG,
    "max_f args as sub_f");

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
    void *storage,
    sc_clinet_run_t op,
    int num_args)
{
    arith_t *arith = storage;
    int i;

    if (lk_register(md, name, &arith->out) < 0) {
        return -1;
    }
    for (i = 0; i < num_args; i++) {
        if (lk_request(args[ARITHMETIC_SUB_F_ARG_POS + i].name, LK_TYPE_FLOAT, (const void **) &arith->in[i]) < 0) {
            return -1;
        }
    }

    sc_register_client(args[ARITHMETIC_SUB_F_ARG_SCHEDULE].sched, &arith->client, arith_sch_init, op, arith);
    return 0;
}

/* Op: add */
static void arith_sch_run_add(
    void *storage)
{
    arith_add_t *a = storage;
    float sum = 0.0f;
    int i;

    for (i = 0; i < a->in->count; i++) {
        sum += *(const float *) a->in->in[i];
    }
    a->out = sum;
}
MD_STORAGE(arithmetic_add_f, arith_add_t);

int arithmetic_add_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    arith_add_t *a = storage;

    a->in = args[ARITHMETIC_ADD_F_ARG_IN].list;
    if (lk_register(md, name, &a->out) < 0) {
        return -1;
    }
    sc_register_client(args[ARITHMETIC_ADD_F_ARG_SCHEDULE].sched, &a->client, arith_sch_init, arith_sch_run_add, a);
    return 0;
}

/* Op: sub */
static void arith_sch_run_sub(
    void *storage)
{
    arith_t *a = storage;
    a->out = *a->in[0] - *a->in[1];
}
MD_STORAGE(arithmetic_sub_f, arith_t);

int arithmetic_sub_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return arith_init(md, name, args, storage, arith_sch_run_sub, 2);
}

/* Op: mul */
static void arith_sch_run_mul(
    void *storage)
{
    arith_t *a = storage;
    a->out = *a->in[0] * *a->in[1];
}
MD_STORAGE(arithmetic_mul_f, arith_t);

int arithmetic_mul_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return arith_init(md, name, args, storage, arith_sch_run_mul, 2);
}

/* Op: div */
static void arith_sch_run_div(
    void *storage)
{
    arith_t *a = storage;
    a->out = *a->in[0] / *a->in[1];
}
MD_STORAGE(arithmetic_div_f, arith_t);

int arithmetic_div_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return arith_init(md, name, args, storage, arith_sch_run_div, 2);
}

/* Op negate */
static void arith_sch_run_neg(
    void *storage)
{
    arith_t *a = storage;
    a->out = -*a->in[0];
}
MD_STORAGE(arithmetic_neg_f, arith_t);

int arithmetic_neg_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return arith_init(md, name, args, storage, arith_sch_run_neg, 1);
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
MD_STORAGE(arithmetic_min_f, arith_t);

int arithmetic_min_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return arith_init(md, name, args, storage, arith_sch_run_min, 2);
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
MD_STORAGE(arithmetic_max_f, arith_t);

int arithmetic_max_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return arith_init(md, name, args, storage, arith_sch_run_max, 2);
}

/* Op: clamp */
static void arith_sch_run_clamp(
    void *storage)
{
    arith_clamp_t *c = storage;
    c->out = limit_apply(*c->in, *c->min, *c->max);
}
MD_STORAGE(arithmetic_clamp_f, arith_clamp_t);

int arithmetic_clamp_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    arith_clamp_t *c = storage;

    if (lk_register(md, name, &c->out) < 0) {
        return -1;
    }
    if (lk_request(args[ARITHMETIC_CLAMP_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &c->in) < 0 ||
        lk_request(args[ARITHMETIC_CLAMP_F_ARG_MIN].name, LK_TYPE_FLOAT, (const void **) &c->min) < 0 ||
        lk_request(args[ARITHMETIC_CLAMP_F_ARG_MAX].name, LK_TYPE_FLOAT, (const void **) &c->max) < 0) {
        return -1;
    }

    sc_register_client(args[ARITHMETIC_CLAMP_F_ARG_SCHEDULE].sched, &c->client, arith_sch_init, arith_sch_run_clamp, c);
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
MD_STORAGE(arithmetic_map_f, arith_map_t);

int arithmetic_map_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    arith_map_t *m = storage;
    float in_min = args[ARITHMETIC_MAP_F_ARG_IN_MIN].const_float;
    float in_max = args[ARITHMETIC_MAP_F_ARG_IN_MAX].const_float;
    float out_min = args[ARITHMETIC_MAP_F_ARG_OUT_MIN].const_float;
    float out_max = args[ARITHMETIC_MAP_F_ARG_OUT_MAX].const_float;

    if (in_min == in_max) {
        cf_error("Empty input range");
        return -1;
    }

    m->scale = (out_max - out_min) / (in_max - in_min);
    m->offset = out_min - in_min * m->scale;
    m->lo = out_min < out_max ? out_min : out_max;
    m->hi = out_min < out_max ? out_max : out_min;

    if (lk_register(md, name, &m->out) < 0) {
        return -1;
    }
    if (lk_request(args[ARITHMETIC_MAP_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &m->in) < 0) {
        return -1;
    }

    sc_register_client(args[ARITHMETIC_MAP_F_ARG_SCHEDULE].sched, &m->client, arith_sch_init, arith_sch_run_map, m);
    return 0;
}
