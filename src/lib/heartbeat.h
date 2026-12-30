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
 * Heartbeat: the value of a link of type heartbeat
 *
 * The monitored schedule issues a heartbeat on each run, and any other schedule reads how old it is. A schedule that
 * stops issues none, so its heartbeat ages. Memory that is overwritten or a wrong pointer is no heartbeat.
 *
 * It proves that its issuer ran, not that what the schedule computed is right. It is no permit to arm: the type is
 * another one, and with the keys of heartbeats no permit is a heartbeat at any time, nor a heartbeat a permit.
 *
 * The time is the model time in milliseconds, modulo 2^32: 49.7 days after the last issue a heartbeat is young again,
 * for the age that the reader accepts.
 */

/* The largest age that a reader can accept */
#define HEARTBEAT_AGE_MAX_MS 60000

/**
 * A heartbeat, written by one issuer and read by any number of readers, without a lock
 *
 * Zeroed memory, as from rtos_alloc(), is the null heartbeat, which is too old at any time.
 */
typedef struct heartbeat_s {
    rtos_atomic_u32_t words[2];
} heartbeat_t;

/**
 * Issues a heartbeat with the present time
 */
void heartbeat_issue(heartbeat_t *heartbeat);

/**
 * Writes the null heartbeat, which is too old at any time
 */
void heartbeat_revoke(heartbeat_t *heartbeat);

/**
 * Returns true if the heartbeat is younger than age_ms, at most HEARTBEAT_AGE_MAX_MS
 *
 * False from age_ms on, and possibly in the millisecond before it. A reader checks at each run.
 */
bool heartbeat_is_younger(
    const heartbeat_t *heartbeat,
    uint32_t age_ms);

/**
 * Issues a heartbeat as heartbeat_issue() does at a given time
 */
void heartbeat_issue_at(
    heartbeat_t *heartbeat,
    model_time_t now);

/**
 * Returns what heartbeat_is_younger() returns at a given time
 */
bool heartbeat_is_younger_at(
    const heartbeat_t *heartbeat,
    uint32_t age_ms,
    model_time_t now);
