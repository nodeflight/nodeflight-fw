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
 * The copies of integration/task_memory.h for the host, which has no rights of memory: the copy asserts that the memory does
 * not belong to another stage, or for a read to a later one. The stack of a task is in no stage here, so this does not
 * find a write to the memory of the kernel.
 */

#include "integration/task_memory.h"

#include "integration/rtos.h"
#include "integration/stage.h"

#include <stdint.h>
#include <string.h>

bool task_memory_is_trusted(
    void)
{
    return rtos_task_stage(rtos_task_current()) == 0;
}

/*
 * A buffer that starts in the memory of a stage is in that memory as a whole. Without a sum of address and size, which
 * could wrap
 */
static bool task_memory_is_whole(
    uint16_t owner,
    const void *memory,
    size_t size)
{
    return owner == 0 || size <= (size_t) (stage_get_range(owner).end - (const uint8_t *) memory);
}

void task_memory_read(
    void *dst,
    const void *task_src,
    size_t size)
{
    const uint16_t owner = stage_get_by_address(task_src);

    RTOS_ASSERT(
        task_memory_is_trusted() ||
        (owner <= rtos_task_stage(rtos_task_current()) && task_memory_is_whole(owner, task_src, size)));
    memcpy(dst, task_src, size);
}

void task_memory_write(
    void *task_dst,
    const void *src,
    size_t size)
{
    const uint16_t owner = stage_get_by_address(task_dst);

    RTOS_ASSERT(
        task_memory_is_trusted() ||
        ((owner == 0 || owner == rtos_task_stage(rtos_task_current())) && task_memory_is_whole(owner, task_dst, size)));
    memcpy(task_dst, src, size);
}
