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
#include "core/log.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "lib/arming.h"
#include "module/arming/arming_always_md.h"

#include "integration/rtos.h"

static void arming_always_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void arming_always_sched_run(
    void *storage)
{
    arming_issue(storage);
}

typedef struct arming_always_s {
    sc_client_t client;
    arming_permit_t out;
} arming_always_t;

MD_STORAGE(arming_always, arming_always_t);

int arming_always_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    arming_always_t *always = storage;
    arming_permit_t *out = &always->out;

    arming_revoke(out);
    if (lk_register(md, name, out) < 0) {
        return -1;
    }
    log_synced_println("[arming warning]: Permit at all times: %s", (name != NULL) ? name : "-");

    sc_register_client(
        args[ARMING_ALWAYS_ARG_SCHEDULE].sched,
        &always->client,
        arming_always_sched_init,
        arming_always_sched_run,
        out);
    return 0;
}
