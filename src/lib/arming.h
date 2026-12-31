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

/*
 * Permit to arm: the value of a link of type arming
 *
 * A permit is valid for a fixed time after its issue, so a producer that stops without a disarm disarms its consumers
 * too. It protects against wrong data, such as a wrong pointer, memory that is overwritten or a value that no longer
 * changes. It does not protect against a producer that issues permits when it must not.
 *
 * The time is the model time, in a simulation the simulated one. The end of a permit relies on it: if the model time
 * stood still while schedules run on, a permit would not end, and only its producer could disarm, with
 * arming_revoke().
 */

/* From the issue to the end of a permit: the longest time that consumers stay armed after their producer stops */
#define ARMING_LIFETIME_MS 200

/**
 * A permit, written by one producer and read by any number of consumers, without a lock
 *
 * Both words hold the time of issue, each scrambled in its own way, so each one checks the other (lib/stamp.h). A
 * struct, so that a bool or an integer does not convert to it. Zeroed memory, as from rtos_alloc(), is a null permit,
 * which is never valid.
 */
typedef struct arming_permit_s {
    rtos_atomic_u32_t words[2];
} arming_permit_t;

/**
 * Issues a permit, valid from now on for ARMING_LIFETIME_MS
 */
void arming_issue(arming_permit_t *permit);

/**
 * Writes the null permit, which is never valid
 */
void arming_revoke(arming_permit_t *permit);

/**
 * Returns true if the permit is valid now
 *
 * A consumer checks at each run. Everything but true means not armed. An expired permit is not valid again for 139
 * years.
 */
bool arming_is_valid(const arming_permit_t *permit);

/**
 * Issues a permit as arming_issue() does at a given time
 */
void arming_issue_at(
    arming_permit_t *permit,
    model_time_t now);

/**
 * Returns what arming_is_valid() returns at a given time
 */
bool arming_is_valid_at(
    const arming_permit_t *permit,
    model_time_t now);
