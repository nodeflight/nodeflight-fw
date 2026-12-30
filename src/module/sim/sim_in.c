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

#include "module/sim/sim_in.h"
#include "module/sim/sim_batch.h"
#include "module/sim/sim_in_md.h"
#include "module/sim/sim.h"

#include "core/config.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "core/str_dup.h"
#include "integration/rtos.h"
#include "lib/strops.h"

#include <stddef.h>

struct sim_in_s {
    sc_client_t client;
    sim_in_t *next;
    const char *name;
    lk_type_t type;
    /* value: of the simulated world now; out: what the module saw at the last run */
    union {
        /* LK_TYPE_FLOAT */
        struct {
            float value;
            float out;
        } f;
        /* LK_TYPE_BOOL */
        struct {
            bool value;
            bool out;
        } b;
    } u;
};

/* In the order of the `mod` lines; only the loader adds one */
static sim_in_t *sim_ins;

static void sim_in_sch_init(
    float period_sec,
    void *storage)
{
}

static void sim_in_sch_run_f(
    void *storage)
{
    sim_in_t *in = storage;

    in->u.f.out = in->u.f.value;
}

static void sim_in_sch_run_b(
    void *storage)
{
    sim_in_t *in = storage;

    in->u.b.out = in->u.b.value;
}

/**
 * Allocates an input of a type, or returns NULL after reporting an error; its value and output are 0 or false
 */
static sim_in_t *sim_in_create(
    const char *channel,
    lk_type_t type)
{
    sim_in_t *in;

    if (!sim_check_name(channel)) {
        return NULL;
    }
    if (sim_in_get_by_name(channel) != NULL) {
        cf_error("Dup input %s", channel);
        return NULL;
    }

    in = sim_batch_malloc(sizeof(sim_in_t));
    if (str_dup(&in->name, channel) < 0) {
        return NULL;
    }
    in->type = type;
    return in;
}

static void sim_in_add(
    sim_in_t *in,
    sc_t *sched,
    sc_clinet_run_t run)
{
    sim_in_t **link = &sim_ins;

    sc_register_client(sched, &in->client, sim_in_sch_init, run, in);
    while (*link != NULL) {
        link = &(*link)->next;
    }
    *link = in;
}

MD_NO_STORAGE(sim_in_sim_in_f);

int sim_in_sim_in_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    sim_in_t *in = sim_in_create(args[SIM_IN_SIM_IN_F_ARG_NAME].name, LK_TYPE_FLOAT);

    if (in == NULL || lk_register(md, name, &in->u.f.out) < 0) {
        return -1;
    }
    sim_in_add(in, args[SIM_IN_SIM_IN_F_ARG_SCHEDULE].sched, sim_in_sch_run_f);
    return 0;
}

MD_NO_STORAGE(sim_in_sim_in_b);

int sim_in_sim_in_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    sim_in_t *in = sim_in_create(args[SIM_IN_SIM_IN_B_ARG_NAME].name, LK_TYPE_BOOL);

    if (in == NULL || lk_register(md, name, &in->u.b.out) < 0) {
        return -1;
    }
    sim_in_add(in, args[SIM_IN_SIM_IN_B_ARG_SCHEDULE].sched, sim_in_sch_run_b);
    return 0;
}

sim_in_t *sim_in_get_next(
    const sim_in_t *in)
{
    return (in == NULL) ? sim_ins : in->next;
}

sim_in_t *sim_in_get_by_name(
    const char *name)
{
    sim_in_t *in = sim_ins;

    while (in != NULL && strops_cmp(in->name, name) != 0) {
        in = in->next;
    }
    return in;
}

const char *sim_in_get_name(
    const sim_in_t *in)
{
    return in->name;
}

lk_type_t sim_in_get_type(
    const sim_in_t *in)
{
    return in->type;
}

bool sim_in_set_float(
    sim_in_t *in,
    float value)
{
    if (in->type != LK_TYPE_FLOAT) {
        return false;
    }
    in->u.f.value = value;
    return true;
}

bool sim_in_set_bool(
    sim_in_t *in,
    bool value)
{
    if (in->type != LK_TYPE_BOOL) {
        return false;
    }
    in->u.b.value = value;
    return true;
}
