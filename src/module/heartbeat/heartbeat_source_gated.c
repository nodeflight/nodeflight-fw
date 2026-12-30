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

#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "lib/heartbeat.h"
#include "module/heartbeat/heartbeat_source_gated_md.h"

#include <stdbool.h>

typedef struct heartbeat_source_gated_s {
    sc_client_t client;
    const bool *healthy;
    heartbeat_t out;
} heartbeat_source_gated_t;

static void heartbeat_source_gated_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void heartbeat_source_gated_sched_run(
    void *storage)
{
    heartbeat_source_gated_t *source = storage;

    if (*source->healthy) {
        heartbeat_issue(&source->out);
    } else {
        heartbeat_revoke(&source->out);
    }
}

MD_STORAGE(heartbeat_source_gated, heartbeat_source_gated_t);

int heartbeat_source_gated_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    heartbeat_source_gated_t *source = storage;

    heartbeat_revoke(&source->out);
    if (lk_register(md, name, &source->out) < 0 ||
        lk_request(args[HEARTBEAT_SOURCE_GATED_ARG_HEALTHY].name, LK_TYPE_BOOL, (const void **) &source->healthy) < 0) {
        return -1;
    }

    sc_register_client(
        args[HEARTBEAT_SOURCE_GATED_ARG_SCHEDULE].sched,
        &source->client,
        heartbeat_source_gated_sched_init,
        heartbeat_source_gated_sched_run,
        source);
    return 0;
}
