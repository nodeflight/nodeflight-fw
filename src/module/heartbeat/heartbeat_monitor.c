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
#include "core/module.h"
#include "core/scheduler.h"
#include "lib/heartbeat.h"
#include "module/heartbeat/heartbeat_monitor_md.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct heartbeat_monitor_s {
    sc_client_t client;
    const heartbeat_t *in;
    uint32_t max_age_ms;
    bool healthy;
} heartbeat_monitor_t;

static void heartbeat_monitor_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void heartbeat_monitor_sched_run(
    void *storage)
{
    heartbeat_monitor_t *mon = storage;

    mon->healthy = heartbeat_is_younger(mon->in, mon->max_age_ms);
}

MD_STORAGE(heartbeat_monitor, heartbeat_monitor_t);

int heartbeat_monitor_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    heartbeat_monitor_t *mon = storage;
    float max_age_ms = args[HEARTBEAT_MONITOR_ARG_MAX_AGE].const_float * 1000.0f;

    /* The negated compare rejects a NaN. The lower limit is half a millisecond below 1 ms, for the rounding of 0.001 */
    if (!(max_age_ms >= 0.5f && max_age_ms <= (float) HEARTBEAT_AGE_MAX_MS)) {
        cf_error("Bad max_age, 0.001<=x<=%d", HEARTBEAT_AGE_MAX_MS / 1000);
        return -1;
    }
    mon->max_age_ms = (uint32_t) (max_age_ms + 0.5f);
    mon->healthy = false;

    if (lk_register(md, name, &mon->healthy) < 0 ||
        lk_request(args[HEARTBEAT_MONITOR_ARG_IN].name, LK_TYPE_HEARTBEAT, (const void **) &mon->in) < 0) {
        return -1;
    }

    sc_register_client(
        args[HEARTBEAT_MONITOR_ARG_SCHEDULE].sched,
        &mon->client,
        heartbeat_monitor_sched_init,
        heartbeat_monitor_sched_run,
        mon);
    return 0;
}
