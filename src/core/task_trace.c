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

#include "core/task_trace.h"
#include "integration/rtos.h"
#include "FreeRTOS.h"
#include "task.h"
#include "core/log.h"
#include "core/scheduler.h"
#include <stdlib.h>

#define TASK_TRACE_NUM_TASKS 32

#if configUSE_TRACE_FACILITY

static const char *task_state_name[] = {
    [eRunning] = "running",
    [eReady] = "ready",
    [eBlocked] = "blocked",
    [eSuspended] = "suspended",
    [eDeleted] = "deleted",
    [eInvalid] = "invalid",
};

typedef struct {
    /* The handle is valid from the creation of the task, the rest from the first print */
    TaskStatus_t status;
    configRUN_TIME_COUNTER_TYPE runtime_total_last;
    configRUN_TIME_COUNTER_TYPE runtime_since_last;
} task_trace_task_t;

/* In the order of creation, as tasks are never deleted */
static task_trace_task_t task_trace_tasks[TASK_TRACE_NUM_TASKS];
static uint32_t task_trace_task_count;
static task_trace_task_t *task_trace_sorted[TASK_TRACE_NUM_TASKS];
static configRUN_TIME_COUNTER_TYPE task_trace_last_runtime;

void task_trace_init(
    void)
{
    task_trace_last_runtime = rtos_time_us();
}

void task_trace_task_created(
    void *task)
{
    if (task_trace_task_count < TASK_TRACE_NUM_TASKS) {
        task_trace_tasks[task_trace_task_count].status.xHandle = task;
        task_trace_task_count++;
    }
}

static int task_trace_cmp(
    const void *ela,
    const void *elb)
{
    const task_trace_task_t *ta = *(task_trace_task_t *const *) ela;
    const task_trace_task_t *tb = *(task_trace_task_t *const *) elb;

    if (ta->runtime_since_last < tb->runtime_since_last) {
        return 1;
    } else if (ta->runtime_since_last > tb->runtime_since_last) {
        return -1;
    } else {
        return 0;
    }
}

/**
 * Returns the share of a task in percent, at most 100
 *
 * On a computer the clock does not start at 0, and the kernel adds its start to the time of the first task.
 */
static int task_trace_percent(
    configRUN_TIME_COUNTER_TYPE part,
    configRUN_TIME_COUNTER_TYPE total)
{
    return (part < total) ? (int) (100.0f * (float) part / (float) total) : 100;
}

void task_trace_print(
    void)
{
    uint32_t num_tasks = task_trace_task_count;
    configRUN_TIME_COUNTER_TYPE runtime = rtos_time_us();
    configRUN_TIME_COUNTER_TYPE tot_since_last;
    uint32_t i;

    tot_since_last = runtime - task_trace_last_runtime;
    task_trace_last_runtime = runtime;

    /*
     * Not uxTaskGetSystemState(), which suspends the scheduler while it searches the free stack of all tasks: hundreds
     * of microseconds without a run of any schedule
     */
    for (i = 0; i < num_tasks; i++) {
        task_trace_task_t *t = &task_trace_tasks[i];

        vTaskGetInfo(t->status.xHandle, &t->status, pdTRUE, eInvalid);
        t->runtime_since_last = t->status.ulRunTimeCounter - t->runtime_total_last;
        t->runtime_total_last = t->status.ulRunTimeCounter;
        task_trace_sorted[i] = t;
    }

    qsort(task_trace_sorted, num_tasks, sizeof(task_trace_sorted[0]), task_trace_cmp);

    log_synced_println("");
    log_synced_println("num_tasks = %lu", (unsigned long) uxTaskGetNumberOfTasks());
    log_synced_println("ID ................name ....state time ...prio free");
    for (i = 0; i < num_tasks; i++) {
        const task_trace_task_t *t = task_trace_sorted[i];
        log_synced_println(
            "%2lu %-20s %9s %3d%% %2lu (%2lu) %4u",
            t->status.xTaskNumber,
            t->status.pcTaskName,
            task_state_name[t->status.eCurrentState],
            task_trace_percent(t->runtime_since_last, tot_since_last),
            t->status.uxCurrentPriority,
            t->status.uxBasePriority,
            t->status.usStackHighWaterMark);
    }

    sc_log_timing();
}

void task_trace_run(
    void)
{
    vTaskDelay(pdMS_TO_TICKS(1000));
    for (;;) {
        task_trace_print();
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
#else

void task_trace_init(
    void)
{
}

void task_trace_task_created(
    void *task)
{
}

void task_trace_print(
    void)
{
}

void task_trace_run(
    void)
{
}
#endif
