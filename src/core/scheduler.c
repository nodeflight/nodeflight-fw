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
#include "core/config.h"
#include "core/identity.h"
#include "lib/strops.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "integration/kernel_object.h"
#include "integration/rtos.h"

#include "core/log.h"
#include "core/model_time.h"
#include "tinyprintf.h"

#define SCHEDULER_NOTIFY_EXECUTE (1 << 0)
#define SCHEDULER_TIMEOUT_MS     1000

typedef RTOS_TASK_STACK(SYS_ALLOCATION_SC_STACK_WORDS) sc_task_stack_t;

typedef struct sc_client_s sc_client_t;

/* An entry of a module in a schedule */
struct sc_client_s {
    sc_client_t *next;
    sc_clinet_init_t init;
    sc_clinet_run_t run;
    /* NULL without a check */
    sc_client_check_t check;
    void *storage;
};

struct sc_s {
    sc_t *next;
    sc_client_t *clients;
    /* The end of the list of clients */
    sc_client_t **clients_end;
    /* Changed in a critical section, read by sc_task without one, see sc_remove_tap() */
    sc_tap_t *volatile taps;
    rtos_task_t *task;
    volatile int clients_initialized;
    float period_sec;
    /* Set by sc_start(); before, the task runs no client and keeps no timing */
    volatile bool started;
    /* Written by sc_task only */
    sc_timing_t timing;
    sc_handle_t handle;
    char name[];
};

static sc_t *sc_schedulers;
static rtos_core_mutex_t sc_mutex;

static void sc_task(void *storage);

sc_t *sc_get(
    const char *name)
{
    sc_t *cur;
    sc_t *sched;

    if (!rtos_core_mutex_take(&sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }
    sched = NULL;
    for (cur = sc_schedulers; cur != NULL && sched == NULL; cur = cur->next) {
        if (strops_cmp(cur->name, name) == 0) {
            sched = cur;
        }
    }

    rtos_core_mutex_give(&sc_mutex);
    return sched;
}

uint16_t sc_get_count(
    void)
{
    sc_t *cur;
    uint16_t count = 0;

    if (!rtos_core_mutex_take(&sc_mutex, RTOS_WAIT_FOREVER)) {
        return 0;
    }
    for (cur = sc_schedulers; cur != NULL; cur = cur->next) {
        count++;
    }
    rtos_core_mutex_give(&sc_mutex);
    return count;
}

sc_t *sc_get_by_index(
    uint16_t index)
{
    sc_t *cur;

    if (!rtos_core_mutex_take(&sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }
    for (cur = sc_schedulers; cur != NULL && index > 0; cur = cur->next) {
        index--;
    }
    rtos_core_mutex_give(&sc_mutex);
    return cur;
}

const char *sc_get_name(
    const sc_t *sched)
{
    return sched->name;
}

int sc_get_priority(
    const sc_t *sched)
{
    return (int) rtos_task_priority(sched->task) - SYS_ALLOCATION_SC_PRIORITY_BASE;
}

void sc_get_timing(
    const sc_t *sched,
    sc_timing_t *timing)
{
    /* One run of the schedule task must not land between the reads of its fields */
    rtos_critical_enter();
    *timing = sched->timing;
    rtos_critical_exit();
}

void sc_log_timing(
    void)
{
    sc_t *sched;
    sc_timing_t timing;
    log_line_t line;
    int i;

    log_synced_println("....schedule ......runs ..period .....max ....exec .....max");
    /*
     * Walked without sc_mutex: a full log waits for the transmission of NFCP, whose task can wait for the mutex. A
     * schedule is never removed, and its next is final before the list includes it.
     */
    for (sched = sc_get_by_index(0); sched != NULL; sched = sched->next) {
        sc_get_timing(sched, &timing);
        const uint32_t fig[4] = {timing.period_last_us, timing.period_max_us, timing.exec_last_us, timing.exec_max_us};

        log_begin_line(&line);
        log_printf(&line, "%-12s %10lu", sched->name, (unsigned long) timing.runs);
        for (i = 0; i < 4; i++) {
            /* The period needs two runs, the execution time one */
            if (timing.runs > (i < 2 ? 1u : 0u)) {
                log_printf(&line, " %8lu", (unsigned long) fig[i]);
            } else {
                log_printf(&line, " %8s", "-");
            }
        }
        log_synced_finish_line(&line);
    }
}

void sc_init(
    void)
{
    sc_schedulers = NULL;
    rtos_core_mutex_init(&sc_mutex);
}

int sc_register_client(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    void *storage)
{
    return sc_register_checked_client(sched, init, run, NULL, storage);
}

int sc_register_checked_client(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    sc_client_check_t check,
    void *storage)
{
    sc_client_t *client;

    if (rtos_alloc((void **) &client, sizeof(*client)) < 0) {
        return -1;
    }
    client->init = init;
    client->run = run;
    client->check = check;
    client->storage = storage;

    /* The task of a running schedule walks the clients meanwhile: this one is complete before it is linked in */
    rtos_compiler_barrier();
    *sched->clients_end = client;
    sched->clients_end = &client->next;
    return 0;
}

sc_t *sc_define(
    const char *name,
    int priority)
{
    sc_t *sched;
    sc_task_stack_t *task_stack;

    if (priority < 0 || priority >= SYS_ALLOCATION_SC_PRIORITY_COUNT) {
        return NULL;
    }

    /* Only the loader defines schedules, so none of the name comes up between the check and the end */
    if (sc_get(name) != NULL) {
        return NULL;
    }

    /* Complete before the other tasks can find it */
    if (rtos_alloc((void **) &sched, sizeof(sc_t) + strlen(name) + 1) < 0 ||
        rtos_alloc_stage((void **) &task_stack, sizeof(*task_stack)) < 0 ||
        kernel_object_register(KERNEL_OBJECT_SCHEDULE, sched, &sched->handle.index) < 0) {
        return NULL;
    }
    strcpy(sched->name, name);
    sched->clients_end = &sched->clients;
    sched->period_sec = -1.0f;

    if (RTOS_TASK_SCHEDULE(name, priority, &sched->task, task_stack, sc_task, sched) < 0) {
        return NULL;
    }

    if (!rtos_core_mutex_take(&sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }
    sched->next = sc_schedulers;
    sc_schedulers = sched;

    rtos_core_mutex_give(&sc_mutex);
    return sched;
}

int sc_configure_source(
    sc_t *sched,
    float period_sec)
{
    if (sched->period_sec >= 0.0f) {
        cf_error("Sch %s has source", sched->name);
        return -1;
    }
    sched->period_sec = period_sec;
    return 0;
}

void sc_set_period(
    sc_t *sched,
    float period_sec)
{
    sched->period_sec = period_sec;
}

float sc_get_period(
    const sc_t *sched)
{
    return (sched->period_sec >= 0.0f) ? sched->period_sec : 0.0f;
}

/*
 * The tasks of several nfcp instances add and remove taps, of equal priority, so the list needs protection between
 * them as well.
 */
void sc_add_tap(
    sc_t *sched,
    sc_tap_t *tap)
{
    rtos_critical_enter();
    tap->next = sched->taps;
    sched->taps = tap;
    rtos_critical_exit();
}

void sc_remove_tap(
    sc_t *sched,
    sc_tap_t *tap)
{
    sc_tap_t *cur;

    rtos_critical_enter();
    if (sched->taps == tap) {
        sched->taps = tap->next;
    } else {
        for (cur = sched->taps; cur != NULL; cur = cur->next) {
            if (cur->next == tap) {
                cur->next = tap->next;
                break;
            }
        }
    }
    rtos_critical_exit();
}

rtos_event_t sc_get_trigger(
    const sc_t *sched)
{
    return (rtos_event_t) {.task = sched->task, .bits = SCHEDULER_NOTIFY_EXECUTE};
}

void sc_trigger(
    sc_t *sched)
{
    rtos_task_notify(sched->task, RTOS_NOTIFY_EVENT, SCHEDULER_NOTIFY_EXECUTE);
}

sc_handle_t sc_get_handle(
    const sc_t *sched)
{
    return sched != NULL ? sched->handle : (sc_handle_t) {0};
}

void sc_trigger_handle(
    sc_handle_t handle)
{
    sc_trigger(kernel_object_get(handle.index, KERNEL_OBJECT_SCHEDULE));
}

/**
 * Runs the checks of the clients of a schedule that are not yet initialized; returns the first reason, or NULL
 */
static const char *sc_check_clients(
    const sc_t *sched)
{
    const sc_client_t *cli;
    const char *reason;
    int cur_client = 0;

    for (cli = sched->clients; cli != NULL; cli = cli->next) {
        if (cur_client >= sched->clients_initialized && cli->check != NULL) {
            reason = cli->check(sched->period_sec, cli->storage);
            if (reason != NULL) {
                return reason;
            }
        }
        cur_client++;
    }
    return NULL;
}

int sc_start(
    char *reason)
{
    const char *failed;
    sc_t *sched;
    const sc_client_t *cli;
    int cur_client;

    /*
     * Walked without sc_mutex: the init of a client can wait for the log, and a full log waits for the transmission of
     * NFCP, whose task can wait for the mutex. Only the loader, the caller, changes the list and adds clients.
     *
     * Checked before any client initializes, so no client of a failing start runs
     */
    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
        if (!sched->started && sched->period_sec < 0.0f) {
            /* No module of the configuration drives the schedule */
            tfp_snprintf(reason, IDENTITY_REASON_SIZE, "No period %s", sched->name);
            return -1;
        }
        failed = sc_check_clients(sched);
        if (failed != NULL) {
            tfp_snprintf(reason, IDENTITY_REASON_SIZE, "%s, sch %s", failed, sched->name);
            return -1;
        }
    }

    /* Also the clients that joined a running schedule: its task runs a client once the count includes it */
    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
        cur_client = 0;
        for (cli = sched->clients; cli != NULL; cli = cli->next) {
            if (cur_client >= sched->clients_initialized) {
                cli->init(sched->period_sec, cli->storage);
                sched->clients_initialized = cur_client + 1;
            }
            cur_client++;
        }
        sched->started = true;
    }
    return 0;
}

void sc_task(
    void *storage)
{
    sc_t *sched = (sc_t *) storage;

    const sc_client_t *cli;
    const sc_tap_t *tap;
    int clients_left;

    uint32_t notify_value;
    model_time_t start;
    model_time_t last_start = {0};
    uint32_t exec_start;
    uint32_t exec;

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &notify_value, rtos_ms_to_ticks(SCHEDULER_TIMEOUT_MS));
        if (notify_value & SCHEDULER_NOTIFY_EXECUTE && sched->started) {
            start = model_time_now();
            exec_start = rtos_time_us();
            /*
             * Clients are never removed, and sc_start() raises the count only after a client is initialized: every
             * client within the count is complete. A later stage may append clients meanwhile; the walk ends at the
             * count.
             */
            clients_left = sched->clients_initialized;
            for (cli = sched->clients; clients_left > 0; cli = cli->next) {
                cli->run(cli->storage);
                clients_left--;
            }

            /* Read after the clients: a client can block, and the taps can change meanwhile */
            for (tap = sched->taps; tap != NULL; tap = tap->next) {
                tap->run(start, tap->storage);
            }

            /* Unsigned 32-bit differences stay correct across the wrap of the counter */
            exec = rtos_time_us() - exec_start;
            sched->timing.exec_last_us = exec;
            if (exec > sched->timing.exec_max_us) {
                sched->timing.exec_max_us = exec;
            }
            if (sched->timing.runs > 0) {
                sched->timing.period_last_us = (uint32_t) model_time_elapsed_us(start, last_start);
                if (sched->timing.period_last_us > sched->timing.period_max_us) {
                    sched->timing.period_max_us = sched->timing.period_last_us;
                }
            }
            last_start = start;
            if (sched->timing.runs < UINT32_MAX) {
                sched->timing.runs++;
            }
        }
    }
}
