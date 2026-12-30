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

#include "integration/stage.h"

#include "integration/heap.h"
#include "integration/rtos.h"

#include <stddef.h>

typedef struct stage_s stage_t;

struct stage_s {
    /** The stage before this one, or NULL */
    const stage_t *previous;
    const uint8_t *start;
};

/** The last stage, or NULL */
static const stage_t *stage_last;
static uint16_t stage_count;

int stage_begin(
    void)
{
    stage_t *stage;

    if (rtos_alloc((void **) &stage, sizeof(*stage)) < 0) {
        return -1;
    }
    stage->previous = stage_last;
    stage->start = heap_get_stage_end();
    stage_last = stage;
    stage_count++;
    return 0;
}

uint16_t stage_get_count(
    void)
{
    return stage_count;
}

stage_range_t stage_get_range(
    uint16_t number)
{
    const stage_t *stage = stage_last;
    const uint8_t *end = heap_get_stage_end();
    uint16_t current;

    RTOS_ASSERT(number >= 1 && number <= stage_count);
    for (current = stage_count; current > number; current--) {
        end = stage->start;
        stage = stage->previous;
    }
    return (stage_range_t) {.start = stage->start, .end = end};
}

uint16_t stage_get_by_address(
    const void *address)
{
    const uint8_t *byte = address;
    const uint8_t *end = heap_get_stage_end();
    const stage_t *stage;
    uint16_t number = stage_count;

    /* The memory of the stages is one block, which ends at the end of the last one */
    if (byte >= end) {
        return 0;
    }
    for (stage = stage_last; stage != NULL && byte < stage->start; stage = stage->previous) {
        number--;
    }
    return number;
}
