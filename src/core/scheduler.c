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
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "integration/rtos.h"

#include "core/log.h"
#include "core/model_time.h"
#include "tinyprintf.h"

#define SCHEDULER_CLIENTS_PER_POOL 32
#define SCHEDULER_NOTIFY_EXECUTE   (1 << 0)
#define SCHEDULER_TIMEOUT_MS       1000

typedef struct sc_client_pool_s sc_client_pool_t;

struct sc_client_s {
    sc_clinet_init_t init;
    sc_clinet_run_t run;
    /* NULL without a check */
    sc_client_check_t check;
    void *storage;
};

struct sc_client_pool_s {
    sc_client_pool_t *next;
    sc_client_t clients[SCHEDULER_CLIENTS_PER_POOL];
};

struct sc_s {
    sc_t *next;
    sc_client_pool_t *clients;
    /* Changed in a critical section, read by sc_task without one, see sc_remove_tap() */
    sc_tap_t *volatile taps;
    char *name;
    rtos_task_t *task;
    volatile int clients_initialized;
    float period_sec;
    /* Set by sc_start(); before, the task runs no client and keeps no timing */
    volatile bool started;
    /* Written by sc_task only */
    sc_timing_t timing;
};

static sc_t *sc_schedulers;
static rtos_mutex_t *sc_mutex;

static void sc_task(void *storage);

sc_t *sc_get(
    const char *name)
{
    sc_t *cur;
    sc_t *sched;

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }
    sched = NULL;
    for (cur = sc_schedulers; cur != NULL && sched == NULL; cur = cur->next) {
        if (strops_cmp(cur->name, name) == 0) {
            sched = cur;
        }
    }

    rtos_mutex_give(sc_mutex);
    return sched;
}

uint16_t sc_get_count(
    void)
{
    sc_t *cur;
    uint16_t count = 0;

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return 0;
    }
    for (cur = sc_schedulers; cur != NULL; cur = cur->next) {
        count++;
    }
    rtos_mutex_give(sc_mutex);
    return count;
}

sc_t *sc_get_by_index(
    uint16_t index)
{
    sc_t *cur;

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }
    for (cur = sc_schedulers; cur != NULL && index > 0; cur = cur->next) {
        index--;
    }
    rtos_mutex_give(sc_mutex);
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

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return;
    }
    log_println("....schedule ......runs ..period .....max ....exec .....max");
    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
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
        log_finish_line(&line);
    }
    rtos_mutex_give(sc_mutex);
}

void sc_init(
    void)
{
    sc_schedulers = NULL;
    sc_mutex = rtos_mutex_create();
}

sc_client_t *sc_register_client(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    void *storage)
{
    int i;
    sc_client_pool_t *pool;
    sc_client_pool_t **link;
    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }

    /* Add to existing pool, exit if successful */
    for (link = &sched->clients; *link != NULL; link = &(*link)->next) {
        for (i = 0; i < SCHEDULER_CLIENTS_PER_POOL; i++) {
            sc_client_t *cli = &(*link)->clients[i];
            if (cli->init == NULL) {
                cli->init = init;
                cli->run = run;
                cli->storage = storage;
                rtos_mutex_give(sc_mutex);
                return cli;
            }
        }
    }
    /* An allocation that fails does not return: the lock would stay taken, and the earlier stages need it */
    rtos_mutex_give(sc_mutex);

    /*
     * No space left, add pool at end, which is still there without the lock: only the loader adds pools.
     * rtos_malloc() zeroes it: next and the free slots are NULL.
     */
    pool = rtos_malloc(sizeof(sc_client_pool_t));
    pool->clients[0].init = init;
    pool->clients[0].run = run;
    pool->clients[0].storage = storage;

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }
    /*
     * The task of a running schedule walks the pools without the mutex: the pool is complete before it is linked in.
     * A single core: the compiler, not the CPU, could move the stores past the link.
     */
    atomic_signal_fence(memory_order_release);
    *link = pool;

    rtos_mutex_give(sc_mutex);
    return &pool->clients[0];
}

sc_t *sc_define(
    const char *name,
    int priority)
{
    sc_t *sched;

    if (priority < 0 || priority >= SYS_ALLOCATION_SC_PRIORITY_COUNT) {
        return NULL;
    }

    /* Only the loader defines schedules, so none of the name comes up between the check and the end */
    if (sc_get(name) != NULL) {
        return NULL;
    }

    /* Allocated without the lock, see sc_register_client(), and complete before the other tasks can find it */
    sched = rtos_malloc(sizeof(sc_t));
    sched->name = strops_dup(name);
    sched->period_sec = -1.0f;

    RTOS_TASK_SCHEDULE(name, priority, &sched->task, sc_task, sched);

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }
    sched->next = sc_schedulers;
    sc_schedulers = sched;

    rtos_mutex_give(sc_mutex);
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

float sc_get_period(
    const sc_t *sched)
{
    return (sched->period_sec >= 0.0f) ? sched->period_sec : 0.0f;
}

/*
 * The tasks of several nfcp instances add and remove taps, of equal priority, so the list needs protection between
 * them as well. A critical section instead of sc_mutex: sc_log_timing() holds the mutex while it waits for the log,
 * which can wait for the transmission of NFCP.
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

void sc_trigger_from_isr(
    sc_t *sched)
{
    rtos_task_notify_from_isr(sched->task, RTOS_NOTIFY_EVENT, SCHEDULER_NOTIFY_EXECUTE);
}

void sc_trigger(
    sc_t *sched)
{
    rtos_task_notify(sched->task, RTOS_NOTIFY_EVENT, SCHEDULER_NOTIFY_EXECUTE);
}

void sc_set_client_check(
    sc_client_t *client,
    sc_client_check_t check)
{
    client->check = check;
}

/**
 * Runs the checks of the clients of a schedule that are not yet initialized; returns the first reason, or NULL
 */
static const char *sc_check_clients(
    const sc_t *sched)
{
    const sc_client_pool_t *pool;
    const char *reason;
    int cur_client = 0;
    int i;

    for (pool = sched->clients; pool != NULL; pool = pool->next) {
        for (i = 0; i < SCHEDULER_CLIENTS_PER_POOL; i++) {
            const sc_client_t *cli = &pool->clients[i];

            if (cur_client >= sched->clients_initialized && cli->check != NULL) {
                reason = cli->check(sched->period_sec, cli->storage);
                if (reason != NULL) {
                    return reason;
                }
            }
            cur_client++;
        }
    }
    return NULL;
}

int sc_start(
    char *reason)
{
    const char *failed;
    sc_t *sched;
    sc_client_pool_t *pool;
    int cur_client;
    int i;

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        tfp_snprintf(reason, IDENTITY_REASON_SIZE, "No mutex");
        return -1;
    }

    /* Checked before any client initializes, so no client of a failing start runs */
    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
        if (!sched->started && sched->period_sec < 0.0f) {
            /* No module of the configuration drives the schedule */
            tfp_snprintf(reason, IDENTITY_REASON_SIZE, "No period %s", sched->name);
            rtos_mutex_give(sc_mutex);
            return -1;
        }
        failed = sc_check_clients(sched);
        if (failed != NULL) {
            tfp_snprintf(reason, IDENTITY_REASON_SIZE, "%s, sch %s", failed, sched->name);
            rtos_mutex_give(sc_mutex);
            return -1;
        }
    }

    /* Also the clients that joined a running schedule: its task runs a client once the count includes it */
    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
        cur_client = 0;
        for (pool = sched->clients; pool != NULL; pool = pool->next) {
            for (i = 0; i < SCHEDULER_CLIENTS_PER_POOL; i++) {
                if (cur_client >= sched->clients_initialized && pool->clients[i].init != NULL) {
                    pool->clients[i].init(sched->period_sec, pool->clients[i].storage);
                    sched->clients_initialized = cur_client + 1;
                }
                cur_client++;
            }
        }
        sched->started = true;
    }

    rtos_mutex_give(sc_mutex);
    return 0;
}

void sc_task(
    void *storage)
{
    sc_t *sched = (sc_t *) storage;

    sc_client_pool_t *pool;
    const sc_tap_t *tap;
    int i;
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
             * client within the count is complete. A later stage may append a pool meanwhile; the walk ends at the
             * count, before it enters a pool beyond.
             */
            clients_left = sched->clients_initialized;
            for (pool = sched->clients; pool != NULL && clients_left > 0; pool = pool->next) {
                for (i = 0; i < SCHEDULER_CLIENTS_PER_POOL && clients_left > 0; i++) {
                    if (pool->clients[i].run != NULL) {
                        pool->clients[i].run(pool->clients[i].storage);
                    }
                    clients_left--;
                }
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
