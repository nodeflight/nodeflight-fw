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
#include "lib/strops.h"
#include <stddef.h>

#include "integration/rtos.h"

#include "core/log.h"

#define SCHEDULER_CLIENTS_PER_POOL    32
#define SCHEDULER_NOTIFY_EXECUTE      (1 << 0)
#define SCHEDULER_TIMEOUT_MS          1000

typedef struct sc_client_pool_s sc_client_pool_t;

struct sc_client_s {
    sc_clinet_init_t init;
    sc_clinet_run_t run;
    void *storage;
};

struct sc_client_pool_s {
    sc_client_pool_t *next;
    sc_client_t clients[SCHEDULER_CLIENTS_PER_POOL];
};

struct sc_s {
    sc_t *next;
    sc_client_pool_t *clients;
    char *name;
    rtos_task_t *task;
    volatile int clients_initialized;
    float period_sec;
};

static sc_t *sc_schedulers;
static rtos_mutex_t *sc_mutex;
static volatile bool sc_is_enabled;

static void sc_task(
    void *storage);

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

void sc_init(
    void)
{
    sc_schedulers = NULL;
    sc_mutex = rtos_mutex_create();
    sc_is_enabled = false;
}

void sc_enable(
    void)
{
    sc_is_enabled = true;
}

sc_client_t *sc_register_client(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    void *storage)
{
    int i;
    sc_client_pool_t *pool;
    sc_client_pool_t *last_pool;
    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }

    /* Add to existing pool, exit if successful */
    last_pool = NULL;
    for (pool = sched->clients; pool != NULL; pool = pool->next) {
        for (i = 0; i < SCHEDULER_CLIENTS_PER_POOL; i++) {
            sc_client_t *cli = &pool->clients[i];
            if (cli->init == NULL) {
                cli->init = init;
                cli->run = run;
                cli->storage = storage;
                rtos_mutex_give(sc_mutex);
                return cli;
            }
        }
        last_pool = pool;
    }

    /* No space left, add pool at end */
    pool = rtos_malloc(sizeof(sc_client_pool_t));
    pool->clients[0].init = init;
    pool->clients[0].run = run;
    pool->clients[0].storage = storage;

    /* Attach new pool at end */
    if (last_pool == NULL) {
        /* No pool in scheduler, add to scheduler */
        sched->clients = pool;
    } else {
        /* Pool is available, add to end */
        last_pool->next = pool;
    }

    rtos_mutex_give(sc_mutex);
    return &pool->clients[0];
}

sc_t *sc_define(
    const char *name,
    int priority)
{
    sc_t *cur;
    sc_t *sched;

    if (priority < 0 || priority >= SYS_ALLOCATION_SC_PRIORITY_COUNT) {
        return NULL;
    }

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return NULL;
    }

    sched = NULL;

    /* Protect against concurrent double creation */
    for (cur = sc_schedulers; cur != NULL && sched == NULL; cur = cur->next) {
        if (strops_cmp(cur->name, name) == 0) {
            rtos_mutex_give(sc_mutex);
            return NULL;
        }
    }

    sched = rtos_malloc(sizeof(sc_t));
    sched->name = strops_dup(name);
    sched->period_sec = -1.0f;

    RTOS_TASK_SCHEDULE(name, priority, &sched->task, sc_task, sched);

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
        return -1;
    }
    sched->period_sec = period_sec;
    return 0;
}

void sc_trigger_from_isr(
    sc_t *sched)
{
    rtos_task_notify_from_isr(sched->task, SCHEDULER_NOTIFY_EXECUTE);
}

void sc_trigger(
    sc_t *sched)
{
    rtos_task_notify(sched->task, SCHEDULER_NOTIFY_EXECUTE);
}

int sc_init_clients(
    void)
{
    sc_t *sched;
    sc_client_pool_t *pool;
    int cur_client;
    int i;

    if (!rtos_mutex_take(sc_mutex, RTOS_WAIT_FOREVER)) {
        return -1;
    }

    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
        if (sched->period_sec < 0.0f) {
            rtos_mutex_give(sc_mutex);
            return -1;
        }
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
    }

    rtos_mutex_give(sc_mutex);
    return 0;
}

void sc_task(
    void *storage)
{
    sc_t *sched = (sc_t *) storage;

    sc_client_pool_t *pool;
    int i;
    int clients_left;

    uint32_t notify_value;

    for (;;) {
        rtos_task_notify_wait(0x00ffffff, &notify_value, rtos_ms_to_ticks(SCHEDULER_TIMEOUT_MS));
        if (notify_value & SCHEDULER_NOTIFY_EXECUTE && sc_is_enabled) {
            /*
             * Should not be an issue with races... Any registered client will always be registered, so
             * sched->clients_initialized will only increase. Therefore all clients reached is properly initialized
             */
            clients_left = sched->clients_initialized;
            for (pool = sched->clients; pool != NULL; pool = pool->next) {
                for (i = 0; i < SCHEDULER_CLIENTS_PER_POOL && clients_left > 0; i++) {
                    if (pool->clients[i].run != NULL) {
                        pool->clients[i].run(pool->clients[i].storage);
                    }
                    clients_left--;
                }
            }
        }
    }
}
