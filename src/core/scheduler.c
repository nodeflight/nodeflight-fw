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
#include "lib/strops.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "integration/fast_code.h"
#include "integration/kernel_object.h"
#include "integration/rtos.h"
#include "integration/stage.h"

#include "core/fault_monitor.h"
#include "core/log.h"
#include "core/model_time.h"

#define SCHEDULER_TIMEOUT_MS 1000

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
    /* Of the module, for an error that the check finds */
    uint32_t line;
};

typedef struct sc_client_list_s {
    sc_client_t *first;
    /* The end of the list */
    sc_client_t **end;
    /* From the first on: sc_task runs these */
    volatile uint32_t initialized;
} sc_client_list_t;

typedef enum {
    SC_SOURCE_NONE,
    /* A module or a driver triggers the schedule */
    SC_SOURCE_EXTERNAL,
    /* The schedule runs after every divisor-th run of another one */
    SC_SOURCE_SCHEDULE
} sc_source_type_t;

/* What triggers a schedule. The period follows from it, see sc_get_period() */
typedef struct sc_source_s {
    sc_source_type_t type;
    union {
        /* SC_SOURCE_EXTERNAL */
        struct {
            float period_sec;
        } external;
        /* SC_SOURCE_SCHEDULE */
        struct {
            const sc_t *sched;
            /* The next one that follows the same schedule */
            sc_t *next;
            uint32_t divisor;
            /* Runs of the source until the next trigger; changed by the task of the source only */
            uint32_t left;
        } schedule;
    } u;
} sc_source_t;

struct sc_s {
    sc_t *next;
    sc_client_list_t clients;
    /* Run after the clients */
    sc_client_list_t observers;
    /* The first one that follows this schedule, linked by source.u.schedule.next */
    sc_t *followers;
    /* Changed in a critical section, read by sc_next_run without one, see sc_remove_tap() */
    sc_tap_t *volatile taps;
    rtos_task_t *task;
    sc_source_t source;
    /* Of the definition, for an error at the start */
    uint32_t line;
    /* Reported by sc_task: once for a run that follows one or more lost ones */
    fault_monitor_t *fault_lost;
    /* Set by sc_start(); before, the task runs no client and keeps no timing */
    volatile bool started;
    /* Written by the task of the schedule only, in the kernel, as the three below. Changes at the end of a run only */
    sc_timing_t timing;
    /* Of the last complete run */
    model_time_t last_start;
    /* Of the present run */
    model_time_t run_start;
    /* The same by rtos_time_us(), which a simulation does not set */
    uint32_t run_exec_start;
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

bool sc_is_of_stage(
    const sc_t *sched)
{
    return kernel_object_is_valid(sched->handle.index, KERNEL_OBJECT_SCHEDULE, stage_get_count());
}

static int sc_add_client(
    sc_client_list_t *list,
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
    client->line = cf_get_line();

    /* The task of a running schedule walks the list meanwhile: the entry is complete before it is linked in */
    rtos_compiler_barrier();
    *list->end = client;
    list->end = &client->next;
    return 0;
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
    /* The loader refuses the schedule of another stage before, see core/module.c */
    RTOS_ASSERT(sc_is_of_stage(sched));
    return sc_add_client(&sched->clients, init, run, check, storage);
}

int sc_register_observer(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    void *storage)
{
    RTOS_ASSERT(stage_get_by_address(storage) == 0);
    return sc_add_client(&sched->observers, init, run, NULL, storage);
}

/**
 * Returns the schedule that a schedule follows, or NULL
 */
static const sc_t *sc_get_followed(
    const sc_t *sched)
{
    return (sched->source.type == SC_SOURCE_SCHEDULE) ? sched->source.u.schedule.sched : NULL;
}

/**
 * Sets the source of a schedule that has none; returns 0, or -1 after reporting that it has one
 */
static int sc_set_source(
    sc_t *sched,
    const sc_source_t *source)
{
    if (sched->source.type != SC_SOURCE_NONE) {
        cf_error("Sch %s has source", sched->name);
        return -1;
    }
    sched->source = *source;
    return 0;
}

int sc_follow(
    sc_t *target,
    sc_t *source,
    uint32_t divisor)
{
    const sc_t *cur;
    sc_t **end = &source->followers;

    RTOS_ASSERT(sc_is_of_stage(target) && divisor > 0);
    /* No schedule of a circle would ever run, and sc_get_period() would not end */
    for (cur = source; cur != NULL; cur = sc_get_followed(cur)) {
        if (cur == target) {
            cf_error("Sch %s follows itself", target->name);
            return -1;
        }
    }
    if (sc_set_source(
            target,
            &(const sc_source_t) {
                .type = SC_SOURCE_SCHEDULE,
                .u.schedule = {.sched = source, .divisor = divisor, .left = divisor},
            }) < 0) {
        return -1;
    }

    while (*end != NULL) {
        end = &(*end)->source.u.schedule.next;
    }
    /* As in sc_add_client() */
    rtos_compiler_barrier();
    *end = target;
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
    if (rtos_alloc_fast((void **) &sched, sizeof(sc_t) + strlen(name) + 1) < 0 ||
        rtos_alloc_stage((void **) &task_stack, sizeof(*task_stack)) < 0 ||
        kernel_object_register(KERNEL_OBJECT_SCHEDULE, sched, &sched->handle.index) < 0) {
        return NULL;
    }
    strcpy(sched->name, name);
    sched->line = cf_get_line();
    sched->fault_lost = fault_monitor_register("sch.lost", sched->name);
    if (sched->fault_lost == NULL) {
        return NULL;
    }
    sched->clients.end = &sched->clients.first;
    sched->observers.end = &sched->observers.first;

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
    return sc_set_source(
        sched, &(const sc_source_t) {.type = SC_SOURCE_EXTERNAL, .u.external = {.period_sec = period_sec}});
}

void sc_set_period(
    sc_t *sched,
    float period_sec)
{
    RTOS_ASSERT(sched->source.type == SC_SOURCE_EXTERNAL);
    sched->source.u.external.period_sec = period_sec;
}

float sc_get_period(
    const sc_t *sched)
{
    const sc_t *cur = sched;
    const sc_t *followed;
    float runs = 1.0f;

    for (followed = sc_get_followed(cur); followed != NULL; followed = sc_get_followed(cur)) {
        runs *= (float) cur->source.u.schedule.divisor;
        cur = followed;
    }
    return (cur->source.type == SC_SOURCE_EXTERNAL) ? runs * cur->source.u.external.period_sec : 0.0f;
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

sc_trigger_t sc_get_trigger(
    const sc_t *sched)
{
    return (sc_trigger_t) {.task = sched->task};
}

FAST_CODE void sc_trigger(
    sc_t *sched)
{
    rtos_task_notify_count(sched->task, RTOS_NOTIFY_EVENT);
}

sc_handle_t sc_get_handle(
    const sc_t *sched)
{
    return sched != NULL ? sched->handle : (sc_handle_t) {0};
}

FAST_CODE void sc_trigger_handle(
    sc_handle_t handle)
{
    if (gate_has_kernel_rights()) {
        sc_trigger_handle_kernel(handle);
        return;
    }
    gate_call(GATE_SC_TRIGGER_HANDLE, handle.index, 0, 0, 0);
}

FAST_CODE void sc_trigger_handle_kernel(
    sc_handle_t handle)
{
    sc_trigger(kernel_object_get(handle.index, KERNEL_OBJECT_SCHEDULE));
}

/**
 * Runs the checks of the clients of a schedule that are not yet initialized; returns 0, or -1 after reporting the first
 * failure
 */
static int sc_check_clients(
    const sc_t *sched)
{
    const sc_client_t *cli;
    const char *reason;
    uint32_t cur_client = 0;

    for (cli = sched->clients.first; cli != NULL; cli = cli->next) {
        if (cur_client >= sched->clients.initialized && cli->check != NULL) {
            reason = cli->check(sc_get_period(sched), cli->storage);
            if (reason != NULL) {
                cf_error_at(cli->line, "%s, sch %s", reason, sched->name);
                return -1;
            }
        }
        cur_client++;
    }
    return 0;
}

/**
 * Initializes the clients of a list that are not yet; the task of the schedule runs a client once the count includes it
 */
static void sc_init_clients(
    sc_client_list_t *list,
    float period_sec)
{
    const sc_client_t *cli;
    uint32_t cur_client = 0;

    for (cli = list->first; cli != NULL; cli = cli->next) {
        if (cur_client >= list->initialized) {
            cli->init(period_sec, cli->storage);
            list->initialized = cur_client + 1;
        }
        cur_client++;
    }
}

int sc_start(
    void)
{
    sc_t *sched;

    /*
     * Walked without sc_mutex: the init of a client can wait for the log, and a full log waits for the transmission of
     * NFCP, whose task can wait for the mutex. Only the loader, the caller, changes the list and adds clients.
     *
     * Checked before any client initializes, so no client of a failing start runs
     */
    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
        if (!sched->started && sched->source.type == SC_SOURCE_NONE) {
            /* No module of the configuration drives the schedule, nor those that follow it */
            cf_error_at(sched->line, "No period %s", sched->name);
            return -1;
        }
        if (sc_check_clients(sched) < 0) {
            return -1;
        }
    }

    /* Also the observers that joined a running schedule */
    for (sched = sc_schedulers; sched != NULL; sched = sched->next) {
        sc_init_clients(&sched->clients, sc_get_period(sched));
        sc_init_clients(&sched->observers, sc_get_period(sched));
        sched->started = true;
    }
    return 0;
}

/*
 * Clients are never removed, and sc_start() raises the count only after a client is initialized: every client within the
 * count is complete. A later stage may append observers meanwhile; the walk ends at the count.
 */
static inline void sc_run_clients(
    const sc_client_list_t *list)
{
    const sc_client_t *cli = list->first;
    uint32_t left;

    for (left = list->initialized; left > 0; left--) {
        cli->run(cli->storage);
        cli = cli->next;
    }
}

/*
 * A target that has not started neither counts nor runs: that of a stage that still loads, or that has failed
 */
static inline void sc_trigger_followers(
    const sc_t *sched)
{
    sc_t *follower;

    for (follower = sched->followers; follower != NULL; follower = follower->source.u.schedule.next) {
        if (follower->started && --follower->source.u.schedule.left == 0) {
            follower->source.u.schedule.left = follower->source.u.schedule.divisor;
            sc_trigger(follower);
        }
    }
}

/**
 * Returns the schedule of the calling task. A run in the task of another one would run its observers a second time
 */
static inline sc_t *sc_get_of_task(
    sc_handle_t handle)
{
    sc_t *sched = kernel_object_get(handle.index, KERNEL_OBJECT_SCHEDULE);

    RTOS_ASSERT(sched->task == rtos_task_current());
    return sched;
}

/**
 * Waits for the next trigger of a schedule that has started, and notes the start of the run
 */
FAST_CODE static void sc_wait_trigger(
    sc_t *sched)
{
    /* Since the last run started */
    uint32_t triggers;

    do {
        triggers = (uint32_t) rtos_task_notify_take_kernel(
            RTOS_NOTIFY_EVENT, UINT32_MAX, rtos_ms_to_ticks(SCHEDULER_TIMEOUT_MS));
    } while (triggers == 0 || !sched->started);
    /* One trigger can wait for the end of a run. The run of each further one is lost */
    if (triggers > 1) {
        fault_monitor_report(sched->fault_lost);
    }

    sched->run_start = model_time_now();
    sched->run_exec_start = rtos_time_us();
}

FAST_CODE void sc_wait_run(
    sc_handle_t handle)
{
    if (gate_has_kernel_rights()) {
        sc_wait_run_kernel(handle);
        return;
    }
    gate_call(GATE_SC_WAIT_RUN, handle.index, 0, 0, 0);
}

FAST_CODE void sc_wait_run_kernel(
    sc_handle_t handle)
{
    sc_wait_trigger(sc_get_of_task(handle));
}

FAST_CODE void sc_next_run(
    sc_handle_t handle)
{
    if (gate_has_kernel_rights()) {
        sc_next_run_kernel(handle);
        return;
    }
    gate_call(GATE_SC_NEXT_RUN, handle.index, 0, 0, 0);
}

FAST_CODE void sc_next_run_kernel(
    sc_handle_t handle)
{
    sc_t *sched = sc_get_of_task(handle);
    const sc_tap_t *tap;
    uint32_t exec;

    sc_run_clients(&sched->observers);

    /* Read after the clients: a client can block, and the taps can change meanwhile */
    for (tap = sched->taps; tap != NULL; tap = tap->next) {
        tap->run(sched->run_start, tap->storage);
    }

    /* Unsigned 32-bit differences stay correct across the wrap of the counter */
    exec = rtos_time_us() - sched->run_exec_start;
    sched->timing.exec_last_us = exec;
    if (exec > sched->timing.exec_max_us) {
        sched->timing.exec_max_us = exec;
    }
    if (sched->timing.runs > 0) {
        sched->timing.period_last_us = (uint32_t) model_time_elapsed_us(sched->run_start, sched->last_start);
        if (sched->timing.period_last_us > sched->timing.period_max_us) {
            sched->timing.period_max_us = sched->timing.period_last_us;
        }
    }
    sched->last_start = sched->run_start;
    if (sched->timing.runs < UINT32_MAX) {
        sched->timing.runs++;
    }

    /* Last: a target of higher priority runs at once, after the taps and outside of the execution time */
    sc_trigger_followers(sched);

    sc_wait_trigger(sched);
}

/*
 * On a target with gates, the task runs without privilege: it only reads the schedule. All that belongs to the kernel is
 * in one call between two runs, since each call takes time.
 */
FAST_CODE void sc_task(
    void *storage)
{
    const sc_t *sched = (const sc_t *) storage;

    sc_wait_run(sched->handle);
    for (;;) {
        sc_run_clients(&sched->clients);
        sc_next_run(sched->handle);
    }
}
