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
 * The schedules that run in simulated time, one per `mod` line of `sch_sim`, and their pauses, one per `mod` line of
 * `sch_sim_pause`. The driver (sim.c, sim_batch.c) picks the next due one, sets the simulated time and runs it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct sch_sim_s sch_sim_t;
typedef struct sch_sim_due_s sch_sim_due_t;

/**
 * The due time of a run at a frequency: seconds, and the fraction part / frequency below 1
 *
 * Run n is due at n / frequency seconds, from run 0 at time 0. Exact at every time: rates such as 3 kHz and 1 kHz meet
 * each millisecond, and nothing accumulates.
 */
struct sch_sim_due_s {
    uint64_t sec;
    uint32_t part;
};

/**
 * Moves a due time to the next run
 */
static inline void sch_sim_due_advance(
    sch_sim_due_t *due,
    uint32_t frequency)
{
    due->part++;
    if (due->part == frequency) {
        due->part = 0;
        due->sec++;
    }
}

/**
 * Returns true if due time a is before due time b, each with its frequency
 */
static inline bool sch_sim_due_before(
    const sch_sim_due_t *a,
    uint32_t a_frequency,
    const sch_sim_due_t *b,
    uint32_t b_frequency)
{
    if (a->sec != b->sec) {
        return a->sec < b->sec;
    }
    /* The fractions a.part / a_frequency and b.part / b_frequency, both sides multiplied by both frequencies */
    return (uint64_t) a->part * b_frequency < (uint64_t) b->part * a_frequency;
}

/**
 * Returns a due time in microseconds, rounded down
 *
 * For a whole number of microseconds t, a due time is before t exactly if this value is below t.
 */
static inline uint64_t sch_sim_due_get_us(
    const sch_sim_due_t *due,
    uint32_t frequency)
{
    return due->sec * 1000000 + (uint64_t) due->part * 1000000 / frequency;
}

/**
 * Moves a due time to the first run at or after a time in microseconds
 */
static inline void sch_sim_due_seek(
    sch_sim_due_t *due,
    uint32_t frequency,
    uint64_t time_us)
{
    due->sec = time_us / 1000000;
    due->part = (uint32_t) ((time_us % 1000000 * frequency + 999999) / 1000000);
    if (due->part == frequency) {
        due->part = 0;
        due->sec++;
    }
}

/**
 * Returns the schedule with the earliest due time, of simultaneous ones that of the highest priority, of equal
 * priorities that of the first `mod` line; NULL without a `sch_sim`
 */
sch_sim_t *sch_sim_get_next(void);

/**
 * Returns the due time of the next run in microseconds, rounded down
 */
uint64_t sch_sim_get_due_us(const sch_sim_t *sim);

/**
 * Runs a schedule once and moves its due time to the next run outside of its pauses
 *
 * Called by the driver, below the priority of every schedule: it returns once the schedule, and those that its modules
 * trigger, wait again.
 */
void sch_sim_run(sch_sim_t *sim);
