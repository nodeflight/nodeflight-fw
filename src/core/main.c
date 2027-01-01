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
#include "core/disk_int.h"
#include "core/file.h"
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

#define MAIN_BOOT_PATH "/int/boot.nfnet"

/* Half of the shortest time of a watchdog between two interrupts, 38 ms (target/stm32f/watchdog.c) */
#define MAIN_WATCHDOG_PERIOD_MS 20

static void print_boot_message(
    void)
{
    uint32_t mem_size;
    uint32_t mem_used;
    log_synced_println("");
    log_synced_println("");
    log_synced_println("NodeFlight loaded");
    identity_log_degraded();
    /* After the load: a log output of the configuration misses the lines before its own */
    identity_log();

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
    identity_log();
    rtos_task_suspend_self();
    for (;;) {
    }
}

static void main_watchdog_task(
    void *storage)
{
    for (;;) {
        platform_watchdog_feed();
        rtos_delay(rtos_ms_to_ticks(MAIN_WATCHDOG_PERIOD_MS));
    }
}

void main_task(
    void *storage)
{
    int status;

    log_init();
    fault_monitor_init();
    /* Before the start of the watchdog */
    RTOS_TASK_SYSTEM(WATCHDOG, NULL, main_watchdog_task, NULL);
    platform_post_init();

    random_init();

    lk_init();
    param_init();
    sc_init();

    identity_init();
    file_init();
    status = cf_begin(MAIN_BOOT_PATH);
    /* The configuration would start the endless loop again, while the device may be in motion */
    if (status == 0 && platform_get_reset_cause() == PLATFORM_RESET_WATCHDOG) {
        cf_error("Watchdog reset");
        status = -1;
    }

    disk_access_init();
    if (status == 0) {
        status = disk_int_init();
    }

    task_trace_init();

    /* The loader starts each stage at its end and records a stop in the load status; the identity log shows it */
    if (status == 0) {
        status = cf_init(MAIN_BOOT_PATH);
    }
    rtos_close_alloc();
    if (status != 0 && identity_get_stages_started() == 0) {
        main_stop();
    }

    print_boot_message();

    task_trace_run();
    rtos_task_suspend_self();
}
