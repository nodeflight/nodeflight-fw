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
#include <stdint.h>

/**
 * The table of the objects that modules use, and that are not theirs: locks, queues, drivers and schedules
 *
 * A module holds the index of an object, not its address: the storage of a module is open to every module of its stage,
 * and a changed address would let the kernel write anywhere. The object and the table are kernel memory. Index 0 is never
 * valid, so zeroed storage holds no object.
 *
 * Only the loader adds objects, and none is removed.
 */

/** The table grows by blocks of entries */
#define KERNEL_OBJECT_BLOCK_ENTRIES 16
#define KERNEL_OBJECT_BLOCKS        16

/** The highest index, which is the number of objects that fit */
#define KERNEL_OBJECT_MAX (KERNEL_OBJECT_BLOCKS * KERNEL_OBJECT_BLOCK_ENTRIES - 1)

/* On the host, so that the simulation and the tests find a wrong index, which a chip does not notice */
#if !defined(__arm__)
#define KERNEL_OBJECT_CHECK 1
#endif

typedef enum kernel_object_kind_e {
    KERNEL_OBJECT_NONE,
    KERNEL_OBJECT_MUTEX,
    KERNEL_OBJECT_RECURSIVE_MUTEX,
    KERNEL_OBJECT_QUEUE,
    KERNEL_OBJECT_GPIO,
    KERNEL_OBJECT_SERIAL,
    KERNEL_OBJECT_PWM,
    KERNEL_OBJECT_SPI,
    KERNEL_OBJECT_SCHEDULE
} kernel_object_kind_t;

typedef struct kernel_object_s {
    void *object;
    /** The stage that was loading, or 0 outside of a stage (integration/stage.h) */
    uint16_t stage;
    /** kernel_object_kind_t */
    uint8_t kind;
} kernel_object_t;

/* Read by kernel_object_get() only */
extern kernel_object_t *kernel_object_blocks[KERNEL_OBJECT_BLOCKS];

/**
 * Adds an entry for an object in kernel memory, owned by the stage that loads
 *
 * @param index receives the index; unchanged on failure
 * @return 0, or -1 after reporting it as rtos_alloc(), also when the table is full
 */
__attribute__((warn_unused_result)) int kernel_object_register(
    kernel_object_kind_t kind,
    void *object,
    uint16_t *index);

/**
 * Allocates an object of size bytes, zeroed, and its entry, as kernel_object_register()
 *
 * @param index receives the index; unchanged on failure
 * @return the object, or NULL after reporting it as rtos_alloc(), also when the table is full
 */
void *kernel_object_add(
    kernel_object_kind_t kind,
    size_t size,
    uint16_t *index);

/**
 * Returns whether index is an object of the kind that a task of the stage may use
 *
 * @param stage 0 for a task of the firmware, which may use the objects of every stage
 */
bool kernel_object_is_valid(
    uint16_t index,
    kernel_object_kind_t kind,
    uint16_t stage);

#ifdef KERNEL_OBJECT_CHECK
/**
 * Returns the object at index. Halts when the calling task may not use it, see kernel_object_is_valid()
 */
void *kernel_object_get(
    uint16_t index,
    kernel_object_kind_t kind);
#else
/**
 * Returns the object at index, unchecked: without memory protection, a faulty module can change the object as well
 */
static inline void *kernel_object_get(
    uint16_t index,
    kernel_object_kind_t kind)
{
    (void) kind;
    return kernel_object_blocks[index / KERNEL_OBJECT_BLOCK_ENTRIES][index % KERNEL_OBJECT_BLOCK_ENTRIES].object;
}
#endif
