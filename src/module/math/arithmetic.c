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

typedef struct arith_s arith_t;
typedef struct arith_map_s arith_map_t;

struct arith_s {
    float *in[2];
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
    ARITHMETIC_ADD_F_ARG_IN_2 == ARITHMETIC_ADD_F_ARG_IN_1 + 1,
    "operands follow each other");
_Static_assert(
    ARITHMETIC_SUB_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_SUB_F_ARG_IN_1 == ARITHMETIC_ADD_F_ARG_IN_1 &&
        ARITHMETIC_SUB_F_ARG_IN_2 == ARITHMETIC_ADD_F_ARG_IN_2,
    "sub_f args as add_f");
_Static_assert(
    ARITHMETIC_MUL_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_MUL_F_ARG_IN_1 == ARITHMETIC_ADD_F_ARG_IN_1 &&
        ARITHMETIC_MUL_F_ARG_IN_2 == ARITHMETIC_ADD_F_ARG_IN_2,
    "mul_f args as add_f");
_Static_assert(
    ARITHMETIC_DIV_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_DIV_F_ARG_IN_1 == ARITHMETIC_ADD_F_ARG_IN_1 &&
        ARITHMETIC_DIV_F_ARG_IN_2 == ARITHMETIC_ADD_F_ARG_IN_2,
    "div_f args as add_f");
_Static_assert(
    ARITHMETIC_NEG_F_ARG_SCHEDULE == ARITHMETIC_ADD_F_ARG_SCHEDULE &&
        ARITHMETIC_NEG_F_ARG_IN_1 == ARITHMETIC_ADD_F_ARG_IN_1,
    "neg_f args as add_f");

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
        if (lk_request(args[ARITHMETIC_ADD_F_ARG_IN_1 + i].name, LK_TYPE_FLOAT, (void **) &arith->in[i]) < 0) {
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
