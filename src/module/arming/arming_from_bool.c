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
#include "module/arming/arming_from_bool_md.h"

#include "integration/rtos.h"

typedef struct arming_from_bool_s arming_from_bool_t;

struct arming_from_bool_s {
    sc_client_t client;
    const bool *in;
    arming_permit_t out;
};

static void arming_from_bool_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void arming_from_bool_sched_run(
    void *storage)
{
    arming_from_bool_t *conv = storage;

    if (*conv->in) {
        arming_issue(&conv->out);
    } else {
        arming_revoke(&conv->out);
    }
}

MD_STORAGE(arming_from_bool, arming_from_bool_t);

int arming_from_bool_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    arming_from_bool_t *conv = storage;

    arming_revoke(&conv->out);
    if (lk_register(md, name, &conv->out) < 0 ||
        lk_request(args[ARMING_FROM_BOOL_ARG_IN].name, LK_TYPE_BOOL, (const void **) &conv->in) < 0) {
        return -1;
    }
    log_synced_println("[arming warning]: Permit without sequence: %s", (name != NULL) ? name : "-");

    sc_register_client(
        args[ARMING_FROM_BOOL_ARG_SCHEDULE].sched,
        &conv->client,
        arming_from_bool_sched_init,
        arming_from_bool_sched_run,
        conv);
    return 0;
}
