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

#include <stdint.h>

typedef struct sc_s sc_t;
typedef struct sc_client_s sc_client_t;
typedef struct sc_timing_s sc_timing_t;

/*
 * Timing of a schedule, from its start (sc_start()) on; durations in microseconds. A period needs two runs, an
 * execution time one; before that they are 0. The maxima are never reset. A duration of 2^32 us (about 71 minutes) or
 * more wraps.
 */
struct sc_timing_s {
    uint32_t runs;
    /* Between the starts of the last two runs */
    uint32_t period_last_us;
    uint32_t period_max_us;
    /* Of all clients of a run */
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

typedef void (*sc_clinet_run_t)(
    void *storage);

void sc_init(
    void);

sc_t *sc_define(
    const char *name,
    int priority);

sc_client_t *sc_register_client(
    sc_t *sched,
    sc_clinet_init_t init,
    sc_clinet_run_t run,
    void *storage);

sc_t *sc_get(
    const char *name);

/**
 * Returns the number of schedules
 */
uint16_t sc_get_count(
    void);

/**
 * Returns the schedule at index, from 0, or NULL at or after sc_get_count()
 *
 * The order changes only while the configuration defines schedules.
 */
sc_t *sc_get_by_index(
    uint16_t index);

/**
 * Returns the name of a schedule
 */
const char *sc_get_name(
    const sc_t *sched);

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
void sc_log_timing(
    void);

int sc_configure_source(
    sc_t *sched,
    float period_sec);

void sc_trigger_from_isr(
    sc_t *scheduler);

void sc_trigger(
    sc_t *scheduler);

/**
 * Starts the schedules defined since the last start, at the end of a configuration block
 *
 * Fails, before any client initializes, if one of these schedules has no period source. Otherwise initializes every
 * client not yet initialized, also the clients that joined a schedule started before, and starts the new schedules.
 * A schedule runs only the clients initialized before the run; the links are connected before (lk_connect()), so the
 * clients need no checks of their links at run time.
 *
 * @param reason receives the reason of a failure, IDENTITY_REASON_SIZE bytes (core/identity.h)
 * @return 0, or -1 after writing the reason
 */
int sc_start(
    char *reason);
