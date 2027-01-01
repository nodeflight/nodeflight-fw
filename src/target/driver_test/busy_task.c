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
 * busy_task - uses the processor without a pause below the schedules, for the tests of their priority
 *
 *   mod <name> busy_task <active>
 */

#include "core/link.h"
#include "core/model_time.h"
#include "core/module.h"
#include "integration/rtos.h"
#include "target/driver_test/busy_task_md.h"

#include <stdbool.h>
#include <stdint.h>

/*
 * Not in integration/sys_allocation.h, which has the tasks of the firmware. The priority is that of the loader, below
 * NFCP, the log and USB: the host access works on
 */
#define SYS_ALLOCATION_MD_BUSY_TASK "busy_task", 128, 1

/* Of the model time: a simulation on a busy computer needs more than this time of the wall for a short run */
#define BUSY_TASK_LIMIT_US 5000000u
#define BUSY_TASK_POLL_MS  10

typedef struct busy_task_s {
    const bool *active;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(BUSY_TASK) task_stack;
    bool busy;
} busy_task_t;

static void busy_task_run(
    void *storage)
{
    busy_task_t *busy = storage;
    model_time_t start;

    for (;;) {
        if (*busy->active) {
            busy->busy = true;
            start = model_time_now();
            while (*busy->active && model_time_elapsed_us(model_time_now(), start) < BUSY_TASK_LIMIT_US) {
            }
            busy->busy = false;
        }
        while (*busy->active) {
            rtos_delay(rtos_ms_to_ticks(BUSY_TASK_POLL_MS));
        }
        rtos_delay(rtos_ms_to_ticks(BUSY_TASK_POLL_MS));
    }
}

MD_STORAGE(busy_task, busy_task_t);

int busy_task_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    busy_task_t *busy = storage;

    if (lk_register(md, name, &busy->busy) < 0 ||
        lk_request(args[BUSY_TASK_ARG_ACTIVE].name, LK_TYPE_BOOL, (const void **) &busy->active) < 0) {
        return -1;
    }
    return RTOS_TASK_MODULE(BUSY_TASK, name, &busy->task, &busy->task_stack, busy_task_run, busy);
}
