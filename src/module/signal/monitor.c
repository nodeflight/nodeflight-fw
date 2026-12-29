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
#include "core/config.h"
#include "core/log.h"
#include "lib/strops.h"
#include "module/signal/monitor_md.h"

#include "integration/rtos.h"

#include <math.h>
#include <stdint.h>

/* 2^32: the integer part of a smaller magnitude fits a uint32_t */
#define MONITOR_INT_LIMIT 4294967296.0f

typedef struct monitor_print_s monitor_print_t;

struct monitor_print_s {
    sc_client_t client;
    float *in;
    const char *name;
    uint32_t every;
    /* Runs up to the next line; 1 before the first run, so the first run logs */
    uint32_t left;
};

/* tinyprintf has no float conversion: the value is split into an integer part and a fraction in thousandths. The log
 * line is queued without waiting, so a stalled log output drops lines instead of stalling the schedule. */
static void monitor_print_value(
    const char *name,
    float value)
{
    float mag = fabsf(value);
    const char *sign = (value < 0.0f) ? "-" : "";
    uint32_t whole;
    uint32_t milli;

    if (!(mag < MONITOR_INT_LIMIT)) {
        log_try_println("%s %s%s", name, sign, isnan(value) ? "nan" : (mag == INFINITY ? "inf" : "ovf"));
        return;
    }
    whole = (uint32_t) mag;
    /* Exact difference: whole holds the integer bits of mag, so the fraction loses nothing before the scaling */
    milli = (uint32_t) ((mag - (float) whole) * 1000.0f + 0.5f);
    if (milli >= 1000) {
        /* Cannot overflow: the largest float below 2^32 is 2^32 - 256 */
        whole++;
        milli -= 1000;
    }
    if (whole == 0 && milli == 0) {
        sign = "";
    }
    log_try_println("%s %s%lu.%03lu", name, sign, (unsigned long) whole, (unsigned long) milli);
}

static void monitor_print_sch_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}
static void monitor_print_sch_run(
    void *storage)
{
    monitor_print_t *p = storage;

    if (--p->left == 0) {
        p->left = p->every;
        monitor_print_value(p->name, *p->in);
    }
}

MD_STORAGE(monitor_print_f, monitor_print_t);

int monitor_print_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    monitor_print_t *p = storage;
    int32_t every = args[MONITOR_PRINT_F_ARG_EVERY].const_int;

    if (every < 1) {
        cf_error("Every %ld, min 1", (long) every);
        return -1;
    }

    /* The words of the line do not outlive the load of the line */
    p->name = (name != NULL) ? strops_dup(name) : "-";
    p->every = (uint32_t) every;
    p->left = 1;

    if (lk_request(args[MONITOR_PRINT_F_ARG_IN].name, LK_TYPE_FLOAT, (void **) &p->in) < 0) {
        return -1;
    }

    sc_register_client(
        args[MONITOR_PRINT_F_ARG_SCHEDULE].sched, &p->client, monitor_print_sch_init, monitor_print_sch_run, p);
    return 0;
}
