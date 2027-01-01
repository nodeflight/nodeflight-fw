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

#pragma once

#include "core/model_time.h"
#include "integration/rtos.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct sc_s sc_t;

/** A schedule as a module holds it, see integration/kernel_object.h */
typedef struct sc_handle_s {
    uint16_t index;
} sc_handle_t;

/** What starts a run, for a driver whose interrupt triggers the schedule */
typedef struct sc_trigger_s {
    rtos_task_t *task;
} sc_trigger_t;

typedef struct sc_timing_s sc_timing_t;
typedef struct sc_tap_s sc_tap_t;

/*
 * Timing of a schedule, from its start (sc_start()) on; durations in microseconds. The periods are in model time. The
 * execution times are in time of the RTOS: what the code takes on the processor, also in a simulation. A period needs two
 * runs, an execution time one; before that they are 0. The maxima are never reset. A duration of 2^32 us (about 71
 * minutes) or more wraps.
 */
struct sc_timing_s {
    uint32_t runs;
    /* Between the starts of the last two runs */
    uint32_t period_last_us;
    uint32_t period_max_us;
    /* Of all clients, observers and taps of a run; without the schedules that follow */
    uint32_t exec_last_us;
    uint32_t exec_max_us;
};

typedef enum sc_dir_s {
    SC_DIR_IN,
    SC_DIR_OUT
} sc_dir_t;

typedef void (*sc_clinet_init_t)(
    float period_sec,
    void *storage);

typedef void (*sc_clinet_run_t)(void *storage);

/**
 * Checks the settings of a client against the period of its schedule, before any client of the stage initializes
 *
 * @return NULL, or the reason that stops the load, of at most 30 characters
 */
typedef const char *(*sc_client_check_t)(
    float period_sec,
    const void *storage);

/**
 * Samples a run of a schedule, after its last client and observer; never blocks, see sc_remove_tap()
 *
 * @param start start of the run
 */
typedef void (*sc_tap_run_t)(
    model_time_t start,
    void *storage);

/**
 * A tap, owned by the caller and linked into a schedule by sc_add_tap()
 *
 * run and storage are set before the tap is added. While the tap is in a schedule, only the tap itself may change them.
 */
struct sc_tap_s {
    sc_tap_t *next;
    sc_tap_run_t run;
    void *storage;
};

void sc_init(void);

sc_t *sc_define(
    const char *name,
    int priority);

/**
 * Adds a client at the end of a schedule of the stage that loads. It runs from the start of the stage on (sc_start()).
 * Only the loader adds one
 *
 * The entry is kernel memory, as the schedule: a module cannot change what the schedule calls.
 *
 * @param storage passed to init and run; lives as long as the schedule
 * @return 0, or -1 when the memory is full, reported already, as rtos_alloc()
 */
__attribute__((warn_unused_result)) int sc_register_client(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    void *storage);

/**
 * As sc_register_client(), with a check for settings whose limits depend on the period
 *
 * The period is not known at the `mod` line: the source of the schedule can come on a later line.
 */
__attribute__((warn_unused_result)) int sc_register_checked_client(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    sc_client_check_t check,
    void *storage);

/**
 * Adds an observer to a schedule of any stage: it runs after the last client and before the taps of each run, from the
 * start of the stage that loads on. Only the loader adds one
 *
 * For a privileged module only, as the firmware runs it in the schedule of another stage.
 *
 * @param storage passed to init and run; not in the memory of a stage
 * @return as sc_register_client()
 */
__attribute__((warn_unused_result)) int sc_register_observer(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    void *storage);

/**
 * Makes a schedule run after every divisor-th run of another one, and is its source. Only the loader calls it
 *
 * The task of the source triggers the target at the end of its run, after the taps. The count starts when the target has
 * started. The targets of a source follow in the order of the calls.
 *
 * @param target a schedule of the stage that loads, without a source
 * @param source a schedule of any stage
 * @param divisor above 0
 * @return 0, or -1 after reporting that the target has a source or that the source follows the target
 */
__attribute__((warn_unused_result)) int sc_follow(
    sc_t *target,
    sc_t *source,
    uint32_t divisor);

/**
 * Returns whether the stage that loads has defined the schedule; outside of a stage, true for every schedule
 */
bool sc_is_of_stage(const sc_t *sched);

sc_t *sc_get(const char *name);

/**
 * Returns the number of schedules
 */
uint16_t sc_get_count(void);

/**
 * Returns the schedule at index, from 0, or NULL at or after sc_get_count()
 *
 * The order changes only while the configuration defines schedules.
 */
sc_t *sc_get_by_index(uint16_t index);

/**
 * Returns the name of a schedule
 */
const char *sc_get_name(const sc_t *sched);

/**
 * Returns the priority of a schedule, as given to sc_define()
 */
int sc_get_priority(const sc_t *sched);

/**
 * Copies the timing of a schedule, consistent within one run
 */
void sc_get_timing(
    const sc_t *sched,
    sc_timing_t *timing);

/**
 * Logs one line per schedule: the figures of sc_timing_t
 *
 * "-" marks a figure without a value.
 */
void sc_log_timing(void);

int sc_configure_source(
    sc_t *sched,
    float period_sec);

/**
 * Corrects the nominal period, by the source of the schedule and during the load: the clients read it at their start
 */
void sc_set_period(
    sc_t *sched,
    float period_sec);

/**
 * Returns the nominal period of a schedule in seconds, or 0 for a schedule without a source
 *
 * That of a schedule that follows another one is the period of the other one times the divisor, and 0 as long as the
 * other one has no source. From the end of the stage on, it is final.
 */
float sc_get_period(const sc_t *sched);

/**
 * Adds a tap to a schedule: the schedule task calls it after the last client and observer of each run, within the
 * measured execution time
 *
 * Allocates nothing. The tap is in no schedule. Callable at any time from a task below the priority of every schedule,
 * where a run in progress may include the tap, and from a client or an observer of the schedule, whose run includes it.
 */
void sc_add_tap(
    sc_t *sched,
    sc_tap_t *tap);

/**
 * Removes a tap from its schedule; the tap does not run after the return, and may be added to another schedule
 *
 * The schedule task walks the taps without a lock. The removal waits for no walk, as none is in progress while the
 * caller runs. This holds for a client or an observer of the schedule, which runs before the walk, and for a task that
 * meets these conditions:
 *
 * - The caller is a task below the priority of every schedule (SYS_ALLOCATION_SC_PRIORITY_BASE).
 * - A tap never blocks, so a schedule task in its walk stays ready, and the caller does not run before the walk ends. A
 *   client may block; the walk starts after the last client.
 * - The caller holds no mutex that a task of a schedule or above it can wait for: priority inheritance would raise the
 *   caller above a walk that a higher schedule interrupted.
 */
void sc_remove_tap(
    sc_t *sched,
    sc_tap_t *tap);

/**
 * Returns the trigger for sc_trigger_from_isr()
 */
sc_trigger_t sc_get_trigger(const sc_t *sched);

/**
 * As sc_trigger(), from an interrupt
 */
static inline void sc_trigger_from_isr(
    const sc_trigger_t *trigger)
{
    rtos_task_notify_count_from_isr(trigger->task, RTOS_NOTIFY_EVENT);
}

void sc_trigger(sc_t *scheduler);

/**
 * Returns the handle of a schedule, or of none for NULL, for a module that triggers it when it runs
 */
sc_handle_t sc_get_handle(const sc_t *sched);

/**
 * As sc_trigger(), for a module: a schedule of its own stage
 */
void sc_trigger_handle(sc_handle_t handle);

/** sc_trigger_handle() in the kernel, see integration/gate.h */
void sc_trigger_handle_kernel(sc_handle_t handle);

/**
 * Waits for the first run of a schedule. Halts in a task other than that of the schedule
 */
void sc_wait_run(sc_handle_t handle);

/** sc_wait_run() in the kernel, see integration/gate.h */
void sc_wait_run_kernel(sc_handle_t handle);

/**
 * Ends a run, after the clients: runs the observers and the taps, notes the times, triggers the schedules that follow, and
 * waits for the next run. Halts in a task other than that of the schedule
 */
void sc_next_run(sc_handle_t handle);

/** sc_next_run() in the kernel, see integration/gate.h */
void sc_next_run_kernel(sc_handle_t handle);

/**
 * Starts the schedules defined since the last start, at the end of a configuration stage
 *
 * Fails, before any client initializes, if one of these schedules has no period source, or if the check of a new client
 * fails (sc_register_checked_client()). Otherwise initializes every client and observer not yet initialized, also the
 * observers that joined a schedule started before, and starts the new schedules.
 * A schedule runs only the clients initialized before the run; the links are connected before (lk_connect()), so the
 * clients need no checks of their links at run time.
 *
 * @param reason receives the reason of a failure, IDENTITY_REASON_SIZE bytes (core/identity.h)
 * @return 0, or -1 after writing the reason
 */
int sc_start(char *reason);
