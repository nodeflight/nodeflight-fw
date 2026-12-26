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

#include "module/sim/sch_sim.h"
#include "module/sim/sch_sim_md.h"
#include "module/sim/sim.h"

#include "core/config.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"

#include <stddef.h>

/* One run per microsecond, the resolution of the system time */
#define SCH_SIM_FREQUENCY_MAX 1000000

struct sch_sim_s {
    sch_sim_t *next;
    sc_t *sched;
    uint32_t frequency;
    sch_sim_due_t due;
};

/* By falling priority of the schedule, equal ones in the order of their `mod` lines; only the loader adds one */
static sch_sim_t *sch_sims;

int sch_sim_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    sc_t *sched = args[SCH_SIM_ARG_SCHEDULE].sched;
    int32_t frequency = args[SCH_SIM_ARG_FREQUENCY].const_int;
    sch_sim_t **link = &sch_sims;
    sch_sim_t *sim;

    if (frequency < 1 || frequency > SCH_SIM_FREQUENCY_MAX) {
        cf_error("Freq %ld, 1<=x<=%d", (long) frequency, SCH_SIM_FREQUENCY_MAX);
        return -1;
    }
    if (sc_configure_source(sched, 1.0f / (float) frequency) < 0) {
        return -1;
    }

    sim = rtos_malloc(sizeof(sch_sim_t));
    sim->sched = sched;
    sim->frequency = (uint32_t) frequency;
    while (*link != NULL && sc_get_priority((*link)->sched) >= sc_get_priority(sched)) {
        link = &(*link)->next;
    }
    sim->next = *link;
    *link = sim;

    sim_start();
    return 0;
}

sch_sim_t *sch_sim_get_next(
    void)
{
    sch_sim_t *next = sch_sims;
    sch_sim_t *sim;

    if (next == NULL) {
        return NULL;
    }
    /* A simultaneous one later in the list is not before next, so the first of the list stays */
    for (sim = next->next; sim != NULL; sim = sim->next) {
        if (sch_sim_due_before(&sim->due, sim->frequency, &next->due, next->frequency)) {
            next = sim;
        }
    }
    return next;
}

uint64_t sch_sim_get_due_us(
    const sch_sim_t *sim)
{
    return sch_sim_due_get_us(&sim->due, sim->frequency);
}

void sch_sim_run(
    sch_sim_t *sim)
{
    sch_sim_due_advance(&sim->due, sim->frequency);
    sc_trigger(sim->sched);
}
