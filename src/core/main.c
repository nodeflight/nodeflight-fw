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

#include "core/config.h"

#include "platform/platform.h"

#include "core/disk_int.h"
#include "core/resource.h"
#include "core/peripheral.h"
#include "core/scheduler.h"
#include "core/link.h"
#include "core/param.h"
#include "core/random.h"
#include "core/log.h"

#include "integration/heap.h"
#include "integration/rtos.h"

#include "ff.h"

#include "systime.h"
#include "core/task_trace.h"

#include <string.h>

FATFS fs_ext;

static void print_boot_message(
    void)
{
    uint32_t mem_size;
    uint32_t mem_used;
    log_println("");
    log_println("");
    log_println("NodeFlight loaded");

    mem_size = heap_get_size();
    mem_used = heap_get_usage();
    log_println("memory usage: %lu / %lu (%lu%%)", (unsigned long) mem_used, (unsigned long) mem_size,
        (100UL * mem_used) / mem_size);

    log_println("");
}

static void main_task(
    void *storage);

int main(
    void)
{
    rtos_init();
    platform_init();
    systime_init();

    RTOS_TASK_SYSTEM(MAIN, NULL, main_task, NULL);

    rtos_start();
    return 0;
}

static void main_task(
    void *storage)
{
    log_init();

    random_init();

    lk_init();
    param_init();
    sc_init();

    disk_int_init();

    task_trace_init();

    if (0 != cf_init("/int/boot.cfg")) {
        log_println("[load error]: Cannot load config");
        rtos_task_suspend_self();
        for (;;) {
        }
    }

    if (0 != lk_connect()) {
        log_println("[load error]: Cannot connect links");
        rtos_task_suspend_self();
        for (;;) {
        }
    }

    if (0 != sc_init_clients()) {
        log_println("Error: initializing scheduler clients");
        rtos_task_suspend_self();
        for (;;) {
        }
    }

    print_boot_message();

    sc_enable();

    task_trace_run();
    rtos_task_suspend_self();
}
