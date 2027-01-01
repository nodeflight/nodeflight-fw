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
 * report_fault - reports the fault "test.fault" of its name, for the tests of the target `fault` and on boards
 *
 *   mod <name> report_fault <schedule> <every>
 */

#include "core/fault_monitor.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "target/native/fault/report_fault_md.h"

#include <stddef.h>
#include <stdint.h>

typedef struct report_fault_s {
    fault_monitor_t *fault;
    int32_t every;
    int32_t left;
} report_fault_t;

static void report_fault_sched_init(
    float period_sec,
    void *storage)
{
}

static void report_fault_sched_run(
    void *storage)
{
    report_fault_t *report = storage;

    if (--report->left == 0) {
        report->left = report->every;
        fault_monitor_report(report->fault);
    }
}

MD_STORAGE(report_fault, report_fault_t);

int report_fault_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    report_fault_t *report = storage;

    report->every = args[REPORT_FAULT_ARG_EVERY].const_int;
    report->left = report->every;
    report->fault = fault_monitor_register("test.fault", name);
    if (report->fault == NULL) {
        return -1;
    }
    return sc_register_client(
        args[REPORT_FAULT_ARG_SCHEDULE].sched, report_fault_sched_init, report_fault_sched_run, report);
}
