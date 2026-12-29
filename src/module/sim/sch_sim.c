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
#include "module/sim/sim_batch.h"
#include "module/sim/sch_sim_md.h"
#include "module/sim/sim.h"

#include "core/config.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"

#include <stddef.h>

/* One run per microsecond, the resolution of the model time */
#define SCH_SIM_FREQUENCY_MAX 1000000

typedef struct sch_sim_pause_s sch_sim_pause_t;

/* Skips the runs due from after_us on and before until_us */
struct sch_sim_pause_s {
    sch_sim_pause_t *next;
    uint32_t after_us;
    uint32_t until_us;
};

struct sch_sim_s {
    sch_sim_t *next;
    sc_t *sched;
    uint32_t frequency;
    /* By rising time, without overlap */
    sch_sim_pause_t *pauses;
    /* Never in a pause */
    sch_sim_due_t due;
};

/* By falling priority of the schedule, equal ones in the order of their `mod` lines; only the loader adds one */
static sch_sim_t *sch_sims;

/**
 * Moves the due time past the pauses that it is in; one pause can end where the next one starts
 */
static void sch_sim_skip_pauses(
    sch_sim_t *sim)
{
    const sch_sim_pause_t *pause;
    uint64_t due_us;

    for (pause = sim->pauses; pause != NULL; pause = pause->next) {
        due_us = sch_sim_get_due_us(sim);
        if (due_us < pause->after_us) {
            return;
        }
        if (due_us < pause->until_us) {
            sch_sim_due_seek(&sim->due, sim->frequency, pause->until_us);
        }
    }
}

MD_NO_STORAGE(sch_sim);

int sch_sim_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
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

    sim = sim_batch_malloc(sizeof(sch_sim_t));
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

MD_NO_STORAGE(sch_sim_sch_sim_pause);

int sch_sim_sch_sim_pause_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    sc_t *sched = args[SCH_SIM_SCH_SIM_PAUSE_ARG_SCHEDULE].sched;
    int32_t after_us = args[SCH_SIM_SCH_SIM_PAUSE_ARG_AFTER].const_int;
    int32_t until_us = args[SCH_SIM_SCH_SIM_PAUSE_ARG_UNTIL].const_int;
    sch_sim_t *sim = sch_sims;
    sch_sim_pause_t **link;
    sch_sim_pause_t *pause;

    if (after_us < 0 || until_us <= after_us) {
        cf_error("Pause %ld %ld, 0<=x<y", (long) after_us, (long) until_us);
        return -1;
    }
    while (sim != NULL && sim->sched != sched) {
        sim = sim->next;
    }
    if (sim == NULL) {
        cf_error("No sch_sim %s", sc_get_name(sched));
        return -1;
    }

    link = &sim->pauses;
    while (*link != NULL && (*link)->until_us <= (uint32_t) after_us) {
        link = &(*link)->next;
    }
    if (*link != NULL && (*link)->after_us < (uint32_t) until_us) {
        cf_error("Pause %ld %ld overlaps", (long) after_us, (long) until_us);
        return -1;
    }
    pause = sim_batch_malloc(sizeof(sch_sim_pause_t));
    pause->after_us = (uint32_t) after_us;
    pause->until_us = (uint32_t) until_us;
    pause->next = *link;
    *link = pause;

    sch_sim_skip_pauses(sim);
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
    sch_sim_skip_pauses(sim);
    sc_trigger(sim->sched);
}
