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
#include "module/sim/sim_in_md.h"
#include "module/sim/sim.h"

#include "core/config.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "lib/strops.h"

#include <stddef.h>

struct sim_in_s {
    sim_in_t *next;
    const char *name;
    /* Of the simulated world now; out holds what the module saw at the last run */
    float value;
    float out;
};

/* In the order of the `mod` lines; only the loader adds one */
static sim_in_t *sim_ins;

static void sim_in_sch_init(
    float period_sec,
    void *storage)
{
}

static void sim_in_sch_run(
    void *storage)
{
    sim_in_t *in = storage;

    in->out = in->value;
}

int sim_in_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    const char *channel = args[SIM_IN_ARG_NAME].name;
    sim_in_t **link = &sim_ins;
    sim_in_t *in;

    if (!sim_check_name(channel)) {
        return -1;
    }
    if (sim_in_get_by_name(channel) != NULL) {
        cf_error("Dup input %s", channel);
        return -1;
    }

    in = rtos_malloc(sizeof(sim_in_t));
    in->name = strops_dup(channel);
    if (lk_register(md, name, &in->out) < 0) {
        return -1;
    }
    sc_register_client(args[SIM_IN_ARG_SCHEDULE].sched, sim_in_sch_init, sim_in_sch_run, in);

    while (*link != NULL) {
        link = &(*link)->next;
    }
    *link = in;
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

void sim_in_set_value(
    sim_in_t *in,
    float value)
{
    in->value = value;
}
