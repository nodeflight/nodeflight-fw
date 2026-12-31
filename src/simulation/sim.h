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

/*
 * The driver of a simulation: a task below every schedule that runs the schedules of `sch_sim` in the order of their
 * due times and sets the simulated time. It starts once the load has ended.
 *
 * Two modes. In batch mode (sim_batch.h) the simulation runs from the start to a given time, and the process ends. In
 * interactive mode it stands still until sim_run_until(), which NFCP SIM calls.
 *
 * At time T, every run due before T is done, and none due at T or later.
 */

#pragma once

#include "integration/rtos.h"
#include "simulation/sim_in.h"

#include <stdbool.h>
#include <stdint.h>

/**
 * Called by the driver at the end of a run that was not stopped, with the simulation standing still
 */
typedef void (*sim_reached_t)(
    uint64_t time_us,
    void *storage);

typedef enum sim_status_s {
    SIM_STATUS_OK = 0,
    /* The simulation runs */
    SIM_STATUS_BUSY,
    /* The time has passed */
    SIM_STATUS_RANGE,
    /* The input has another type */
    SIM_STATUS_TYPE
} sim_status_t;

/**
 * Makes the model time simulated, and starts the driver of the interactive mode unless a driver exists
 *
 * Called by the loader for each `sch_sim`.
 */
void sim_start(void);

/**
 * Starts func as the driver of the batch mode, before the scheduler starts
 */
void sim_start_batch(
    rtos_task_func_t func,
    void *storage);

/**
 * Checks the name of an input or recorded value: 1 to 64 bytes of printable ASCII (0x21 to 0x7e)
 *
 * @return false after reporting the reason with cf_error()
 */
bool sim_check_name(const char *name);

/**
 * Waits until the load has ended, complete or stopped
 */
void sim_wait_load(void);

/**
 * Returns true if the configuration has a `sch_sim`
 */
bool sim_exists(void);

/**
 * Returns true while the simulation runs: up to the time of sim_run_until(), and always in batch mode
 */
bool sim_is_running(void);

/**
 * Returns the simulated time in microseconds; valid if sim_exists()
 */
uint64_t sim_get_time_us(void);

/**
 * Runs the simulation up to time_us
 *
 * The driver runs below the caller, so the simulation starts once the caller waits. Valid if sim_exists().
 *
 * @param reached called at time_us, also for the current time, which runs nothing
 * @param storage passed to reached; names the caller for sim_stop()
 * @return OK, BUSY, or RANGE for a time before the current one
 */
sim_status_t sim_run_until(
    uint64_t time_us,
    sim_reached_t reached,
    void *storage);

/**
 * Stops the run that storage started: it ends within 1 us of simulated time, and does not call reached. A run of
 * another caller goes on
 */
void sim_stop(const void *storage);

/**
 * Sets the value of a float input from the current time on
 *
 * @return OK, BUSY or TYPE
 */
sim_status_t sim_set_input_float(
    sim_in_t *in,
    float value);

/**
 * Sets the value of a bool input from the current time on
 *
 * @return OK, BUSY or TYPE
 */
sim_status_t sim_set_input_bool(
    sim_in_t *in,
    bool value);
