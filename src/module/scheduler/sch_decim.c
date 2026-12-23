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
#include "core/config.h"
#include "core/module.h"
#include "core/link.h"
#include "module/scheduler/sch_decim_md.h"

#include "integration/rtos.h"
#include <stddef.h>

typedef struct sch_decim_s sch_decim_t;

struct sch_decim_s {
    sc_t *src_sched;
    sc_t *tgt_sched;
    int32_t decimation_factor;
    int32_t current_counter;
};

static void sch_decim_src_init(
    float period_sec,
    void *storage);

static void sch_decim_src_run(
    void *storage);

int sch_decim_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    sch_decim_t *decim;

    decim = rtos_malloc(sizeof(sch_decim_t));

    decim->src_sched = args[SCH_DECIM_ARG_SCHEDULE_IN].sched;
    decim->tgt_sched = args[SCH_DECIM_ARG_SCHEDULE_OUT].sched;
    decim->decimation_factor = args[SCH_DECIM_ARG_DECIMATION_FACTOR].const_int;
    decim->current_counter = decim->decimation_factor;

    /* TODO: Determine frequency from source */
    if (sc_configure_source(decim->tgt_sched, 1.0f / args[SCH_DECIM_ARG_OUT_FREQUENCY].const_int) < 0) {
        cf_error("Schedule has source");
        return -1;
    }

    sc_register_client(decim->src_sched, sch_decim_src_init, sch_decim_src_run, decim);

    return 0;
}

void sch_decim_src_init(
    float period_sec,
    void *storage)
{
    /* Do nothing for now */
}

void sch_decim_src_run(
    void *storage)
{
    sch_decim_t *decim = storage;
    decim->current_counter--;
    if (decim->current_counter == 0) {
        decim->current_counter = decim->decimation_factor;
        sc_trigger(decim->tgt_sched);
    }
}
