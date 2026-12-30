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

/*
 * late_alloc - requests memory after the load, for the tests of the target `fault`
 *
 *   mod - late_alloc <schedule> <size>
 */

#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "platform/native/fault/late_alloc_md.h"

#include <stddef.h>

typedef struct late_alloc_s {
    size_t size;
} late_alloc_t;

static void late_alloc_sched_init(
    float period_sec,
    void *storage)
{
}

/* Ends the program at a request that succeeds */
static void late_alloc_sched_run(
    void *storage)
{
    late_alloc_t *late = storage;
    void *block = NULL;

    RTOS_ASSERT(rtos_alloc(&block, late->size) < 0);
    RTOS_ASSERT(rtos_alloc_stage(&block, late->size) < 0);
    RTOS_ASSERT(block == NULL);
}

MD_STORAGE(late_alloc, late_alloc_t);

int late_alloc_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    late_alloc_t *late = storage;
    void *block;

    late->size = (size_t) args[LATE_ALLOC_ARG_SIZE].const_int;
    if (rtos_alloc(&block, late->size) < 0 || rtos_alloc_stage(&block, late->size) < 0) {
        return -1;
    }
    return sc_register_client(args[LATE_ALLOC_ARG_SCHEDULE].sched, late_alloc_sched_init, late_alloc_sched_run, late);
}
