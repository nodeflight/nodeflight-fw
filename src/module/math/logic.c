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

#include <stdint.h>
#include <string.h>

typedef struct logic_s logic_t;
typedef struct logic_not_s logic_not_t;
typedef struct logic_threshold_s logic_threshold_t;
typedef struct logic_select_s logic_select_t;
typedef struct logic_hold_s logic_hold_t;

struct logic_s {
    sc_client_t client;
    const md_list_t *in;
    bool out;
};

struct logic_not_s {
    sc_client_t client;
    const bool *in;
    bool out;
};

struct logic_threshold_s {
    sc_client_t client;
    const float *in;
    /* The output turns true above hi and false below lo */
    float hi;
    float lo;
    bool out;
};

struct logic_select_s {
    sc_client_t client;
    const bool *sel;
    const float *on;
    const float *off;
    float out;
};

struct logic_hold_s {
    sc_client_t client;
    const bool *follow;
    /* Both of the type of the module: float for hold_f, bool for hold_b, int32_t for hold_i */
    const void *in;
    union {
        float f;
        bool b;
        int32_t i;
    } out;
};

/* logic_init() reads the arguments of or_b by the indices of and_b */
_Static_assert(
    LOGIC_OR_B_ARG_SCHEDULE == LOGIC_AND_B_ARG_SCHEDULE && LOGIC_OR_B_ARG_IN == LOGIC_AND_B_ARG_IN,
    "or_b args as and_b");

/* logic_hold_init() reads the arguments of all types by the indices of hold_f */
_Static_assert(
    LOGIC_HOLD_B_ARG_SCHEDULE == LOGIC_HOLD_F_ARG_SCHEDULE && LOGIC_HOLD_B_ARG_IN == LOGIC_HOLD_F_ARG_IN &&
        LOGIC_HOLD_B_ARG_FOLLOW == LOGIC_HOLD_F_ARG_FOLLOW,
    "hold_b args as hold_f");
_Static_assert(
    LOGIC_HOLD_I_ARG_SCHEDULE == LOGIC_HOLD_F_ARG_SCHEDULE && LOGIC_HOLD_I_ARG_IN == LOGIC_HOLD_F_ARG_IN &&
        LOGIC_HOLD_I_ARG_FOLLOW == LOGIC_HOLD_F_ARG_FOLLOW,
    "hold_i args as hold_f");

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
    void *storage,
    sc_clinet_run_t op)
{
    logic_t *logic = storage;

    logic->in = args[LOGIC_AND_B_ARG_IN].list;
    logic->out = false;

    if (lk_register(md, name, &logic->out) < 0) {
        return -1;
    }

    sc_register_client(args[LOGIC_AND_B_ARG_SCHEDULE].sched, &logic->client, logic_sch_init, op, logic);
    return 0;
}

/**
 * Returns whether an input of the list has the value
 */
static inline bool logic_any(
    const md_list_t *list,
    bool value)
{
    int i;

    for (i = 0; i < list->count; i++) {
        if (*(const bool *) list->in[i] == value) {
            return true;
        }
    }
    return false;
}

/* Op: and */
static void logic_sch_run_and(
    void *storage)
{
    logic_t *l = storage;
    l->out = !logic_any(l->in, false);
}
MD_STORAGE(logic_and_b, logic_t);

int logic_and_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return logic_init(md, name, args, storage, logic_sch_run_and);
}

/* Op: or */
static void logic_sch_run_or(
    void *storage)
{
    logic_t *l = storage;
    l->out = logic_any(l->in, true);
}
MD_STORAGE(logic_or_b, logic_t);

int logic_or_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return logic_init(md, name, args, storage, logic_sch_run_or);
}

/* Op: not */
static void logic_sch_run_not(
    void *storage)
{
    logic_not_t *l = storage;
    l->out = !*l->in;
}
MD_STORAGE(logic_not_b, logic_not_t);

int logic_not_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    logic_not_t *l = storage;

    l->out = false;

    if (lk_register(md, name, &l->out) < 0) {
        return -1;
    }
    if (lk_request(args[LOGIC_NOT_B_ARG_IN].name, LK_TYPE_BOOL, (const void **) &l->in) < 0) {
        return -1;
    }

    sc_register_client(args[LOGIC_NOT_B_ARG_SCHEDULE].sched, &l->client, logic_sch_init, logic_sch_run_not, l);
    return 0;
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
MD_STORAGE(logic_threshold_f, logic_threshold_t);

int logic_threshold_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    logic_threshold_t *t = storage;
    float level = args[LOGIC_THRESHOLD_F_ARG_LEVEL].const_float;
    float hysteresis = args[LOGIC_THRESHOLD_F_ARG_HYSTERESIS].const_float;

    if (!(hysteresis >= 0.0f)) {
        cf_error("Hysteresis <0");
        return -1;
    }

    t->hi = level + hysteresis / 2;
    t->lo = level - hysteresis / 2;
    t->out = false;

    if (lk_register(md, name, &t->out) < 0) {
        return -1;
    }
    if (lk_request(args[LOGIC_THRESHOLD_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &t->in) < 0) {
        return -1;
    }

    sc_register_client(
        args[LOGIC_THRESHOLD_F_ARG_SCHEDULE].sched, &t->client, logic_sch_init, logic_sch_run_threshold, t);
    return 0;
}

/* Op: selection. It copies and does not calculate: a sum weighted with 0 and 1 would let a NaN or an infinity at the
 * other input through. */
static void logic_sch_run_select(
    void *storage)
{
    logic_select_t *s = storage;
    s->out = *s->sel ? *s->on : *s->off;
}
MD_STORAGE(logic_select_f, logic_select_t);

int logic_select_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    logic_select_t *s = storage;

    s->out = 0.0f;

    if (lk_register(md, name, &s->out) < 0) {
        return -1;
    }
    if (lk_request(args[LOGIC_SELECT_F_ARG_SEL].name, LK_TYPE_BOOL, (const void **) &s->sel) < 0 ||
        lk_request(args[LOGIC_SELECT_F_ARG_ON].name, LK_TYPE_FLOAT, (const void **) &s->on) < 0 ||
        lk_request(args[LOGIC_SELECT_F_ARG_OFF].name, LK_TYPE_FLOAT, (const void **) &s->off) < 0) {
        return -1;
    }

    sc_register_client(args[LOGIC_SELECT_F_ARG_SCHEDULE].sched, &s->client, logic_sch_init, logic_sch_run_select, s);
    return 0;
}

/**
 * @param op    copies the input to the output, both of the type
 * @param type  type of the input and the output
 */
static int logic_hold_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage,
    sc_clinet_run_t op,
    lk_type_t type)
{
    logic_hold_t *h = storage;

    /* 0 or false in each type */
    memset(&h->out, 0, sizeof(h->out));

    if (lk_register(md, name, &h->out) < 0) {
        return -1;
    }
    if (lk_request(args[LOGIC_HOLD_F_ARG_IN].name, type, (const void **) &h->in) < 0 ||
        lk_request(args[LOGIC_HOLD_F_ARG_FOLLOW].name, LK_TYPE_BOOL, (const void **) &h->follow) < 0) {
        return -1;
    }

    sc_register_client(args[LOGIC_HOLD_F_ARG_SCHEDULE].sched, &h->client, logic_sch_init, op, h);
    return 0;
}

/* Op: follow or hold, for each type */
static void logic_sch_run_hold_f(
    void *storage)
{
    logic_hold_t *h = storage;
    if (*h->follow) {
        h->out.f = *(const float *) h->in;
    }
}
MD_STORAGE(logic_hold_f, logic_hold_t);

int logic_hold_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return logic_hold_init(md, name, args, storage, logic_sch_run_hold_f, LK_TYPE_FLOAT);
}

static void logic_sch_run_hold_b(
    void *storage)
{
    logic_hold_t *h = storage;
    if (*h->follow) {
        h->out.b = *(const bool *) h->in;
    }
}
MD_STORAGE(logic_hold_b, logic_hold_t);

int logic_hold_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return logic_hold_init(md, name, args, storage, logic_sch_run_hold_b, LK_TYPE_BOOL);
}

static void logic_sch_run_hold_i(
    void *storage)
{
    logic_hold_t *h = storage;
    if (*h->follow) {
        h->out.i = *(const int32_t *) h->in;
    }
}
MD_STORAGE(logic_hold_i, logic_hold_t);

int logic_hold_i_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return logic_hold_init(md, name, args, storage, logic_sch_run_hold_i, LK_TYPE_INT);
}
