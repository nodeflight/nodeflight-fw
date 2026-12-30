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
#include "module/heartbeat/heartbeat_source_md.h"

typedef struct heartbeat_source_s {
    sc_client_t client;
    heartbeat_t out;
} heartbeat_source_t;

static void heartbeat_source_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void heartbeat_source_sched_run(
    void *storage)
{
    heartbeat_source_t *source = storage;

    heartbeat_issue(&source->out);
}

MD_STORAGE(heartbeat_source, heartbeat_source_t);

int heartbeat_source_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    heartbeat_source_t *source = storage;

    heartbeat_revoke(&source->out);
    if (lk_register(md, name, &source->out) < 0) {
        return -1;
    }

    sc_register_client(
        args[HEARTBEAT_SOURCE_ARG_SCHEDULE].sched,
        &source->client,
        heartbeat_source_sched_init,
        heartbeat_source_sched_run,
        source);
    return 0;
}
