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

#include "lib/heartbeat.h"
#include "lib/stamp.h"

/*
 * 8 days apart, so the null heartbeat is too old at any time.
 *
 * The words of a permit, read with these keys, stand for times that differ from its time of issue by an xor with a
 * constant for each word. The two constants differ such that the times are 18 hours apart or more, whatever the time of
 * issue, so no permit is a heartbeat, and the same holds for a heartbeat read as a permit.
 */
static const stamp_keys_t heartbeat_keys = {{0xcdb310b5, 0x14bddfa8}};

void heartbeat_issue_at(
    heartbeat_t *heartbeat,
    model_time_t now)
{
    stamp_write(heartbeat->words, &heartbeat_keys, now);
}

void heartbeat_issue(
    heartbeat_t *heartbeat)
{
    heartbeat_issue_at(heartbeat, model_time_now());
}

void heartbeat_revoke(
    heartbeat_t *heartbeat)
{
    stamp_clear(heartbeat->words);
}

bool heartbeat_is_younger_at(
    const heartbeat_t *heartbeat,
    uint32_t age_ms,
    model_time_t now)
{
    return stamp_is_younger_at(heartbeat->words, &heartbeat_keys, age_ms, now);
}

bool heartbeat_is_younger(
    const heartbeat_t *heartbeat,
    uint32_t age_ms)
{
    return stamp_is_younger(heartbeat->words, &heartbeat_keys, age_ms);
}
