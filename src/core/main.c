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

#include "core/main.h"
#include "core/config.h"

#include "core/disk_access.h"
#include "core/disk_file.h"
#include "core/disk_int.h"
#include "core/identity.h"
#include "core/resource.h"
#include "core/peripheral.h"
#include "core/scheduler.h"
#include "core/link.h"
#include "core/param.h"
#include "core/random.h"
#include "core/fault_monitor.h"
#include "core/log.h"

#include "integration/heap.h"
#include "integration/rtos.h"

#include "core/platform.h"

#include "core/task_trace.h"

#include <string.h>

static const char *const main_reset_causes[] = {
    [PLATFORM_RESET_UNKNOWN] = "unknown",
    [PLATFORM_RESET_POWER_ON] = "power-on",
    [PLATFORM_RESET_BROWN_OUT] = "brown-out",
    [PLATFORM_RESET_PIN] = "pin",
    [PLATFORM_RESET_SOFTWARE] = "software",
    [PLATFORM_RESET_WATCHDOG] = "watchdog",
};

/**
 * Logs the cause of the last reset and the identity
 *
 * After the load: a log output of the configuration misses the lines before its own.
 */
static void main_log_start(
    void)
{
    log_synced_println("reset: %s", main_reset_causes[platform_get_reset_cause()]);
    identity_log();
}

static void print_boot_message(
    void)
{
    uint32_t mem_size;
    uint32_t mem_used;
    log_synced_println("");
    log_synced_println("");
    log_synced_println("NodeFlight loaded");
    identity_log_degraded();
    main_log_start();

    mem_size = heap_get_size();
    mem_used = heap_get_usage();
    log_synced_println(
        "memory usage: %lu / %lu (%lu%%)",
        (unsigned long) mem_used,
        (unsigned long) mem_size,
        (100UL * mem_used) / mem_size);

    log_synced_println("");
}

/**
 * Logs the start with the stop of the load, and halts the load; a stop without a started stage runs nothing
 */
static void main_stop(
    void)
{
    main_log_start();
    rtos_task_suspend_self();
    for (;;) {
    }
}

void main_task(
    void *storage)
{
    int status;

    log_init();
    fault_monitor_init();
    platform_post_init();

    random_init();

    lk_init();
    param_init();
    sc_init();

    disk_access_init();
    disk_file_init();
    disk_int_init();

    task_trace_init();

    /* The loader starts each stage at its end and records a stop in the load status; the identity log shows it */
    identity_init();
    status = cf_init("/int/boot.nfnet");
    rtos_close_alloc();
    if (status != 0 && identity_get_stages_started() == 0) {
        main_stop();
    }

    print_boot_message();

    task_trace_run();
    rtos_task_suspend_self();
}
