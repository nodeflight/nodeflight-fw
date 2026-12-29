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
#include "core/module.h"
#include "core/link.h"
#include "core/model_time.h"
#include "module/signal/timebase_md.h"

#include "integration/rtos.h"

typedef struct timebase_s timebase_t;

/*
 * The mode is the step function: timebase_step_first() until the first run, then timebase_step_measure(). The first
 * run has nothing to measure from and keeps out, which sch_init sets to the nominal period, so the nominal period
 * needs no field of its own. The first step writes last before it switches, so last is valid whenever a step
 * reads it.
 */
struct timebase_s {
    sc_client_t client;
    void (*step)(
        timebase_t *tb,
        model_time_t now);
    float out;
    model_time_t last;
};

static void timebase_step_measure(
    timebase_t *tb,
    model_time_t now)
{
    tb->out = model_time_elapsed_sec(now, tb->last);
    tb->last = now;
}
static void timebase_step_first(
    timebase_t *tb,
    model_time_t now)
{
    tb->last = now;
    tb->step = timebase_step_measure;
}

static void timebase_sch_init(
    float period_sec,
    void *storage)
{
    timebase_t *tb = storage;

    tb->out = period_sec;
    tb->step = timebase_step_first;
}
static void timebase_sch_run(
    void *storage)
{
    timebase_t *tb = storage;

    tb->step(tb, model_time_now());
}

MD_STORAGE(timebase_time_diff_f, timebase_t);

int timebase_time_diff_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    timebase_t *tb = storage;

    if (lk_register(md, name, &tb->out) < 0) {
        return -1;
    }

    sc_register_client(
        args[TIMEBASE_TIME_DIFF_F_ARG_SCHEDULE].sched, &tb->client, timebase_sch_init, timebase_sch_run, tb);
    return 0;
}
