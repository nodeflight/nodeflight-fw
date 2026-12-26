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

#include "module/sim/sim_out.h"
#include "module/sim/sim_out_md.h"
#include "module/sim/sim.h"

#include "core/config.h"
#include "core/link.h"
#include "core/module.h"
#include "integration/rtos.h"
#include "lib/strops.h"

#include <stddef.h>

struct sim_out_s {
    sim_out_t *next;
    const char *name;
    sc_t *sched;
    float *in;
};

/* In the order of the `mod` lines; only the loader adds one */
static sim_out_t *sim_outs;

int sim_out_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    const char *channel = args[SIM_OUT_ARG_NAME].name;
    sim_out_t **link = &sim_outs;
    sim_out_t *out;

    if (!sim_check_name(channel)) {
        return -1;
    }
    for (; *link != NULL; link = &(*link)->next) {
        if (strops_cmp((*link)->name, channel) == 0) {
            cf_error("Dup record %s", channel);
            return -1;
        }
    }

    out = rtos_malloc(sizeof(sim_out_t));
    out->name = strops_dup(channel);
    out->sched = args[SIM_OUT_ARG_SCHEDULE].sched;
    if (lk_request(args[SIM_OUT_ARG_VALUE].name, LK_TYPE_FLOAT, (void **) &out->in) < 0) {
        return -1;
    }
    *link = out;
    return 0;
}

sim_out_t *sim_out_get_next(
    const sim_out_t *out)
{
    return (out == NULL) ? sim_outs : out->next;
}

const char *sim_out_get_name(
    const sim_out_t *out)
{
    return out->name;
}

sc_t *sim_out_get_schedule(
    const sim_out_t *out)
{
    return out->sched;
}

const float *sim_out_get_value_ptr(
    const sim_out_t *out)
{
    return out->in;
}
