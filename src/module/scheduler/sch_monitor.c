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

#include "core/config.h"
#include "core/link.h"
#include "core/model_time.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "module/scheduler/sch_monitor_md.h"

#include "integration/rtos.h"

#include <stdbool.h>
#include <stdint.h>

/* In seconds; the age in microseconds fits in 32 bits */
#define SCH_MONITOR_MAX_AGE_LIMIT 60.0f

typedef struct sch_monitor_s sch_monitor_t;

struct sch_monitor_s {
    sc_client_t client;
    sc_client_t monitored_client;
    uint32_t max_age_us;
    /*
     * First time at which the last run is too old. 0, which is always too old, before the first run. Not wrapped by any
     * uptime: a stopped schedule stays too old.
     *
     * Written by the monitored schedule and read by the other one, of which either can interrupt the other: accessed in
     * a critical section, as the chips take two accesses for 64 bits.
     */
    uint64_t stale_from_us;
    bool healthy;
};

static void sch_monitor_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void sch_monitor_monitored_run(
    void *storage)
{
    sch_monitor_t *mon = storage;
    uint64_t stale_from_us = model_time_now().us + mon->max_age_us + 1;

    rtos_critical_enter();
    mon->stale_from_us = stale_from_us;
    rtos_critical_exit();
}

static void sch_monitor_sched_run(
    void *storage)
{
    sch_monitor_t *mon = storage;
    uint64_t stale_from_us;

    rtos_critical_enter();
    stale_from_us = mon->stale_from_us;
    rtos_critical_exit();

    mon->healthy = model_time_now().us < stale_from_us;
}

MD_STORAGE(sch_monitor, sch_monitor_t);

int sch_monitor_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    sch_monitor_t *mon = storage;
    sc_t *sched = args[SCH_MONITOR_ARG_SCHEDULE].sched;
    sc_t *monitored = args[SCH_MONITOR_ARG_MONITORED].sched;
    float max_age = args[SCH_MONITOR_ARG_MAX_AGE].const_float;

    /* The negated compare rejects a NaN */
    if (!(max_age > 0.0f && max_age <= SCH_MONITOR_MAX_AGE_LIMIT)) {
        cf_error("Bad max_age, 0<x<=%d", (int) SCH_MONITOR_MAX_AGE_LIMIT);
        return -1;
    }
    /* Always healthy, as the output stops with the schedule */
    if (sched == monitored) {
        cf_error("Sch %s monitors itself", sc_get_name(sched));
        return -1;
    }
    mon->max_age_us = (uint32_t) (max_age * 1.0e6f + 0.5f);

    if (lk_register(md, name, &mon->healthy) < 0) {
        return -1;
    }

    sc_register_client(monitored, &mon->monitored_client, sch_monitor_sched_init, sch_monitor_monitored_run, mon);
    sc_register_client(sched, &mon->client, sch_monitor_sched_init, sch_monitor_sched_run, mon);
    return 0;
}
