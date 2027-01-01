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

#include <stdbool.h>
#include <stddef.h>

/**
 * Copies between the kernel and the memory that a task gives in a call
 *
 * The access has the rights of the calling task. A task of a stage can give any address, and the kernel has the right to
 * write everywhere, so the kernel never uses such an address in another way. A wrong one is the same fault as an access
 * of the task itself. A task of the firmware has all rights.
 *
 * Not in an interrupt, whose rights would be those of the interrupted task. Not in a critical section or with a lock
 * held: a fault ends the call there.
 *
 * The target provides these functions, as it knows the rights of a task (integration/gate.h).
 */

/**
 * Returns whether a call may use the memory of the calling task directly, without a copy
 */
bool task_memory_is_trusted(void);

/**
 * Copies size bytes from the memory of the calling task
 */
void task_memory_read(
    void *dst,
    const void *task_src,
    size_t size);

/**
 * Copies size bytes to the memory of the calling task
 */
void task_memory_write(
    void *task_dst,
    const void *src,
    size_t size);
