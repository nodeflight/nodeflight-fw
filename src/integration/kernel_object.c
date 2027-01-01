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

#include "integration/kernel_object.h"

#include "integration/fast_code.h"
#include "integration/rtos.h"
#include "integration/stage.h"

static kernel_object_t *kernel_object_blocks[KERNEL_OBJECT_BLOCKS];
/* The last index in use; the entry at 0 stays empty */
static uint16_t kernel_object_count;

static kernel_object_t *kernel_object_entry(
    uint16_t index)
{
    return &kernel_object_blocks[index / KERNEL_OBJECT_BLOCK_ENTRIES][index % KERNEL_OBJECT_BLOCK_ENTRIES];
}

/**
 * Makes room for the next entry; reports a full table or heap
 */
static int kernel_object_reserve(
    void)
{
    uint16_t next = kernel_object_count + 1;
    kernel_object_t **block;

    if (next > KERNEL_OBJECT_MAX) {
        rtos_report_out_of_memory(RTOS_LIMIT_OBJECTS, KERNEL_OBJECT_MAX);
        return -1;
    }
    /* Also after a failed call, which can leave a block without an object */
    block = &kernel_object_blocks[next / KERNEL_OBJECT_BLOCK_ENTRIES];
    if (*block != NULL) {
        return 0;
    }
    return rtos_alloc_fast((void **) block, KERNEL_OBJECT_BLOCK_ENTRIES * sizeof(kernel_object_t));
}

int kernel_object_register(
    kernel_object_kind_t kind,
    void *object,
    uint16_t *index)
{
    if (kernel_object_reserve() < 0) {
        return -1;
    }
    kernel_object_count++;
    *kernel_object_entry(kernel_object_count) = (kernel_object_t) {
        .object = object,
        .stage = stage_get_count(),
        .kind = kind,
    };
    *index = kernel_object_count;
    return 0;
}

void *kernel_object_add(
    kernel_object_kind_t kind,
    size_t size,
    uint16_t *index)
{
    void *object;

    /* A full table takes no memory for the object */
    if (kernel_object_reserve() < 0 || rtos_alloc(&object, size) < 0 ||
        kernel_object_register(kind, object, index) < 0) {
        return NULL;
    }
    return object;
}

FAST_CODE bool kernel_object_is_valid(
    uint16_t index,
    kernel_object_kind_t kind,
    uint16_t stage)
{
    const kernel_object_t *entry;

    if (index == 0 || index > kernel_object_count) {
        return false;
    }
    entry = kernel_object_entry(index);
    return entry->kind == kind && (stage == 0 || stage == entry->stage);
}

FAST_CODE void *kernel_object_get(
    uint16_t index,
    kernel_object_kind_t kind)
{
    RTOS_ASSERT(kernel_object_is_valid(index, kind, rtos_task_stage(rtos_task_current())));
    return kernel_object_entry(index)->object;
}
