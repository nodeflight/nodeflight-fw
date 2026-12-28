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

#include "module/sim/sim.h"
#include "module/sim/sch_sim.h"

#include "core/config.h"
#include "core/identity.h"
#include "core/model_time.h"
#include "core/nfrec.h"
#include "model_time_sim.h"

#include <stddef.h>

typedef enum {
    /* No driver */
    SIM_MODE_OFF,
    SIM_MODE_BATCH,
    /* Interactive, standing still */
    SIM_MODE_IDLE,
    /* Interactive, on the way to until_us */
    SIM_MODE_RUNNING,
} sim_mode_t;

/* Changed by the driver and by the tasks above it, in critical sections; the member in use follows from mode */
static struct {
    volatile sim_mode_t mode;
    union {
        /* SIM_MODE_RUNNING */
        struct {
            uint64_t until_us;
            /* NULL for a run that was stopped */
            sim_reached_t reached;
            void *storage;
        } running;
    } u;
} sim_state;

static rtos_task_t *sim_driver;

static void sim_task(void *storage);

void sim_start(
    void)
{
    model_time_simulate();
    if (sim_state.mode == SIM_MODE_OFF) {
        sim_state.mode = SIM_MODE_IDLE;
        RTOS_TASK_SYSTEM(SIM, &sim_driver, sim_task, NULL);
    }
}

void sim_start_batch(
    rtos_task_func_t func,
    void *storage)
{
    sim_state.mode = SIM_MODE_BATCH;
    RTOS_TASK_SYSTEM(SIM, &sim_driver, func, storage);
}

bool sim_check_name(
    const char *name)
{
    const char *cur = name;

    while ((uint8_t) *cur >= 0x21 && (uint8_t) *cur <= 0x7e) {
        cur++;
    }
    if (*cur != '\0' || !nfrec_name_fits(name)) {
        cf_error("Bad channel name");
        return false;
    }
    return true;
}

void sim_wait_load(
    void)
{
    while (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        rtos_delay(1);
    }
}

bool sim_exists(
    void)
{
    return sch_sim_get_next() != NULL;
}

bool sim_is_running(
    void)
{
    return sim_state.mode == SIM_MODE_BATCH || sim_state.mode == SIM_MODE_RUNNING;
}

uint64_t sim_get_time_us(
    void)
{
    return model_time_now().us;
}

sim_status_t sim_run_until(
    uint64_t time_us,
    sim_reached_t reached,
    void *storage)
{
    sim_status_t status = SIM_STATUS_OK;

    rtos_critical_enter();
    if (sim_is_running()) {
        status = SIM_STATUS_BUSY;
    } else if (time_us < model_time_now().us) {
        status = SIM_STATUS_RANGE;
    } else {
        sim_state.u.running.until_us = time_us;
        sim_state.u.running.reached = reached;
        sim_state.u.running.storage = storage;
        sim_state.mode = SIM_MODE_RUNNING;
    }
    rtos_critical_exit();

    if (status == SIM_STATUS_OK) {
        rtos_task_notify(sim_driver, RTOS_NOTIFY_EVENT, 1);
    }
    return status;
}

void sim_stop(
    const void *storage)
{
    uint64_t end_us;

    rtos_critical_enter();
    if (sim_state.mode == SIM_MODE_RUNNING && sim_state.u.running.storage == storage) {
        /* The time is that of the last run rounded down, so the runs due with it are before the end too */
        end_us = model_time_now().us + 1;
        if (end_us < sim_state.u.running.until_us) {
            sim_state.u.running.until_us = end_us;
        }
        sim_state.u.running.reached = NULL;
    }
    rtos_critical_exit();
}

sim_status_t sim_set_input_float(
    sim_in_t *in,
    float value)
{
    if (sim_is_running()) {
        return SIM_STATUS_BUSY;
    }
    return sim_in_set_float(in, value) ? SIM_STATUS_OK : SIM_STATUS_TYPE;
}

sim_status_t sim_set_input_bool(
    sim_in_t *in,
    bool value)
{
    if (sim_is_running()) {
        return SIM_STATUS_BUSY;
    }
    return sim_in_set_bool(in, value) ? SIM_STATUS_OK : SIM_STATUS_TYPE;
}

/**
 * Sets the time to that of the next run, or to the end of the way if no run is due before it
 *
 * @return the schedule to run, or NULL at the end, with the simulation standing still
 */
static sch_sim_t *sim_advance(
    void)
{
    sch_sim_t *next = sch_sim_get_next();
    uint64_t due_us = sch_sim_get_due_us(next);
    sim_reached_t reached = NULL;
    void *storage = NULL;
    uint64_t until_us;

    /* sim_stop() moves the end; a run that starts after the check would be behind it */
    rtos_critical_enter();
    until_us = sim_state.u.running.until_us;
    if (due_us < until_us) {
        model_time_set((model_time_t) {.us = due_us});
    } else {
        model_time_set((model_time_t) {.us = until_us});
        reached = sim_state.u.running.reached;
        storage = sim_state.u.running.storage;
        sim_state.mode = SIM_MODE_IDLE;
        next = NULL;
    }
    rtos_critical_exit();

    /* After the state, so that a host that gets the message can start the next run at once */
    if (reached != NULL) {
        reached(until_us, storage);
    }
    return next;
}

static void sim_task(
    void *storage)
{
    sch_sim_t *next;

    sim_wait_load();
    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, RTOS_WAIT_FOREVER);
        while ((next = sim_advance()) != NULL) {
            sch_sim_run(next);
        }
    }
}
