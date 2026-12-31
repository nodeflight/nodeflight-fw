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

#include "lib/arming.h"

#include "integration/fast_code.h"
#include "lib/stamp.h"

/* 12 days apart, so the null permit is not valid at any time */
static const stamp_keys_t arming_keys = {{0x5ba9d417, 0xc2a75e39}};

void arming_issue_at(
    arming_permit_t *permit,
    model_time_t now)
{
    stamp_write(permit->words, &arming_keys, now);
}

FAST_CODE void arming_issue(
    arming_permit_t *permit)
{
    arming_issue_at(permit, model_time_now());
}

FAST_CODE void arming_revoke(
    arming_permit_t *permit)
{
    stamp_clear(permit->words);
}

bool arming_is_valid_at(
    const arming_permit_t *permit,
    model_time_t now)
{
    return stamp_is_younger_at(permit->words, &arming_keys, ARMING_LIFETIME_MS, now);
}

FAST_CODE bool arming_is_valid(
    const arming_permit_t *permit)
{
    return stamp_is_younger(permit->words, &arming_keys, ARMING_LIFETIME_MS);
}
