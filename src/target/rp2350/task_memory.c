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
 * The copies of integration/task_memory.h without protection: each task has the rights of the kernel
 */

#include "integration/task_memory.h"

#include <string.h>

bool task_memory_is_trusted(
    void)
{
    return true;
}

void task_memory_read(
    void *dst,
    const void *task_src,
    size_t size)
{
    memcpy(dst, task_src, size);
}

void task_memory_write(
    void *task_dst,
    const void *src,
    size_t size)
{
    memcpy(task_dst, src, size);
}
