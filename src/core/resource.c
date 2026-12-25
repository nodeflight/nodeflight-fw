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

#include "core/resource.h"
#include "lib/strops.h"
#include "integration/rtos.h"

#include "resource_index.h"

#include <stdbool.h>
#include <stddef.h>

/* Array, indexed according to position in resource_index */
static rs_state_t *rs_states = NULL;

static void rs_init_state(
    void)
{
    if (rs_states == NULL) {
        int mem_size = sizeof(rs_state_t) * resource_index_count;
        rs_states = rtos_malloc(mem_size);
    }
}

rs_state_t *rs_get_state(
    const rs_decl_t *rsc)
{
    rs_init_state();
    return &rs_states[rsc - resource_index];
}

const rs_decl_t *rs_get_by_id(
    int index)
{
    if (index < 0 || index >= resource_index_count) {
        return NULL;
    }
    return &resource_index[index];
}

int rs_get_count(
    void)
{
    return resource_index_count;
}

const rs_decl_t *rs_get_by_tag(
    const char *tag)
{
    int i;
    for (i = 0; i < resource_index_count; i++) {
        if (0 == strops_cmp(resource_index[i].name, tag)) {
            return &resource_index[i];
        }
    }
    return NULL;
}

bool rs_get_place(
    const rs_decl_t *rsc,
    uint8_t *unit,
    uint16_t *member)
{
    if (rsc->num == RS_NUM_NONE) {
        return false;
    }
    *unit = rsc->unit;
    *member = rsc->member;
    return true;
}

bool rs_allocate(
    const rs_decl_t *rsc)
{
    rs_state_t *state = rs_get_state(rsc);
    if (rsc->count_avail > state->count_allocated) {
        state->count_allocated++;
        return true;
    } else {
        return false;
    }
}

void rs_release(
    const rs_decl_t *rsc)
{
    rs_state_t *state = rs_get_state(rsc);
    if (state->count_allocated > 0) {
        state->count_allocated--;
    }
}
