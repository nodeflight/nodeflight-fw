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
 * A time of issue in two words, for links whose value is only valid for some time: permits to arm (lib/arming.h) and
 * heartbeats (lib/heartbeat.h)
 *
 * Both words hold the time in milliseconds, each scrambled in its own way, so each one checks the other. One schedule
 * writes them and any number of others read them, without a lock.
 */

/**
 * The keys of one kind of link, one for each word, so that the words of another kind are not valid for it
 *
 * A word of 0 stands for the time of its key: keys that are far apart make zeroed words invalid at any time.
 */
typedef struct stamp_keys_s {
    uint32_t words[2];
} stamp_keys_t;

/**
 * Writes the time now into both words
 */
void stamp_write(
    rtos_atomic_u32_t words[2],
    const stamp_keys_t *keys,
    model_time_t now);

/**
 * Writes zeros
 */
void stamp_clear(rtos_atomic_u32_t words[2]);

/**
 * Returns true if both words are younger than age_ms at a given time, and not from the future
 *
 * The age is a difference of whole milliseconds, modulo 2^32: at age_ms or more it is always false, and in the last
 * millisecond before it can be false already.
 */
bool stamp_is_younger_at(
    const rtos_atomic_u32_t words[2],
    const stamp_keys_t *keys,
    uint32_t age_ms,
    model_time_t now);

/**
 * Returns what stamp_is_younger_at() returns now
 */
bool stamp_is_younger(
    const rtos_atomic_u32_t words[2],
    const stamp_keys_t *keys,
    uint32_t age_ms);
