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
#include "module/math/logic_md.h"

#include "integration/rtos.h"

typedef struct logic_s logic_t;
typedef struct logic_threshold_s logic_threshold_t;

struct logic_s {
    const bool *in[2];
    bool out;
};

struct logic_threshold_s {
    const float *in;
    /* The output turns true above hi and false below lo */
    float hi;
    float lo;
    bool out;
};

/* logic_init() reads the arguments of all operations by the indices of and_b */
_Static_assert(
    LOGIC_AND_B_ARG_IN_2 == LOGIC_AND_B_ARG_IN_1 + 1,
    "operands follow each other");
_Static_assert(
    LOGIC_OR_B_ARG_SCHEDULE == LOGIC_AND_B_ARG_SCHEDULE && LOGIC_OR_B_ARG_IN_1 == LOGIC_AND_B_ARG_IN_1 &&
        LOGIC_OR_B_ARG_IN_2 == LOGIC_AND_B_ARG_IN_2,
    "or_b args as and_b");
_Static_assert(
    LOGIC_NOT_B_ARG_SCHEDULE == LOGIC_AND_B_ARG_SCHEDULE && LOGIC_NOT_B_ARG_IN_1 == LOGIC_AND_B_ARG_IN_1,
    "not_b args as and_b");

static void logic_sch_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static int logic_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    sc_clinet_run_t op,
    int num_args)
{
    logic_t *logic;
    int i;

    logic = rtos_malloc(sizeof(logic_t));
    logic->out = false;

    if (lk_register(md, name, &logic->out) < 0) {
        return -1;
    }
    for (i = 0; i < num_args; i++) {
        if (lk_request(args[LOGIC_AND_B_ARG_IN_1 + i].name, LK_TYPE_BOOL, (void **) &logic->in[i]) < 0) {
            return -1;
        }
    }

    sc_register_client(args[LOGIC_AND_B_ARG_SCHEDULE].sched, logic_sch_init, op, logic);
    return 0;
}

/* Op: and */
static void logic_sch_run_and(
    void *storage)
{
    logic_t *l = storage;
    l->out = *l->in[0] && *l->in[1];
}
int logic_and_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return logic_init(md, name, args, logic_sch_run_and, 2);
}

/* Op: or */
static void logic_sch_run_or(
    void *storage)
{
    logic_t *l = storage;
    l->out = *l->in[0] || *l->in[1];
}
int logic_or_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return logic_init(md, name, args, logic_sch_run_or, 2);
}

/* Op: not */
static void logic_sch_run_not(
    void *storage)
{
    logic_t *l = storage;
    l->out = !*l->in[0];
}
int logic_not_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return logic_init(md, name, args, logic_sch_run_not, 1);
}

/* Op: comparison with hysteresis. The second compare is negated: a NaN fails it and gives false, where a plain
 * `in < lo` would keep the last output. */
static void logic_sch_run_threshold(
    void *storage)
{
    logic_threshold_t *t = storage;
    float in = *t->in;

    if (in > t->hi) {
        t->out = true;
    } else if (!(in >= t->lo)) {
        t->out = false;
    }
}
int logic_threshold_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    logic_threshold_t *t;
    float level = args[LOGIC_THRESHOLD_F_ARG_LEVEL].const_float;
    float hysteresis = args[LOGIC_THRESHOLD_F_ARG_HYSTERESIS].const_float;

    if (!(hysteresis >= 0.0f)) {
        cf_error("Hysteresis <0");
        return -1;
    }

    t = rtos_malloc(sizeof(logic_threshold_t));
    t->hi = level + hysteresis / 2;
    t->lo = level - hysteresis / 2;
    t->out = false;

    if (lk_register(md, name, &t->out) < 0) {
        return -1;
    }
    if (lk_request(args[LOGIC_THRESHOLD_F_ARG_IN].name, LK_TYPE_FLOAT, (void **) &t->in) < 0) {
        return -1;
    }

    sc_register_client(args[LOGIC_THRESHOLD_F_ARG_SCHEDULE].sched, logic_sch_init, logic_sch_run_threshold, t);
    return 0;
}
