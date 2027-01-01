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
 * The copies of integration/task_memory.h for the ARMv7-M cores, which check each access of a task with a gate
 */

#include "integration/task_memory.h"

#include "integration/fast_code.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdint.h>

/*
 * With the rights of the kernel. The words may be unaligned on each core in use, all ARMv7-M or later. The compiler makes
 * a memcpy() of one word a call
 */
static inline uint32_t task_memory_load_own_word(
    const uint8_t *src)
{
    uint32_t value;

    __asm volatile("ldr %0, [%1]" : "=r"(value) : "r"(src) : "memory");
    return value;
}

static inline void task_memory_store_own_word(
    uint8_t *dst,
    uint32_t value)
{
    __asm volatile("str %0, [%1]" : : "r"(value), "r"(dst) : "memory");
}

/* By words: memcpy() of the C library copies bytes */
static inline void task_memory_copy_own(
    void *dst,
    const void *src,
    size_t size)
{
    uint8_t *to = dst;
    const uint8_t *from = src;

    for (; size >= sizeof(uint32_t); size -= sizeof(uint32_t)) {
        task_memory_store_own_word(to, task_memory_load_own_word(from));
        from += sizeof(uint32_t);
        to += sizeof(uint32_t);
    }
    for (; size > 0; size--) {
        *to++ = *from++;
    }
}

/*
 * LDRT and STRT access the memory as code without privilege does (DDI 0403E.e, A4.6.3). The words may be
 * unaligned (A3.2.1). Only for a task with a gate: for the others, the memory can be that of the kernel, where they fault
 */
static inline uint32_t task_memory_load_word(
    const uint8_t *src)
{
    uint32_t value;

    __asm volatile("ldrt %0, [%1]" : "=r"(value) : "r"(src) : "memory");
    return value;
}

static inline uint8_t task_memory_load_byte(
    const uint8_t *src)
{
    uint32_t value;

    __asm volatile("ldrbt %0, [%1]" : "=r"(value) : "r"(src) : "memory");
    return (uint8_t) value;
}

static inline void task_memory_store_word(
    uint8_t *dst,
    uint32_t value)
{
    __asm volatile("strt %0, [%1]" : : "r"(value), "r"(dst) : "memory");
}

static inline void task_memory_store_byte(
    uint8_t *dst,
    uint8_t value)
{
    __asm volatile("strbt %0, [%1]" : : "r"((uint32_t) value), "r"(dst) : "memory");
}

/* A task without a gate has the rights of the kernel all the time: each one while the protection is off */
FAST_CODE bool task_memory_is_trusted(
    void)
{
    return pvTaskGetThreadLocalStoragePointer(NULL, 0) == NULL;
}

FAST_CODE void task_memory_read(
    void *dst,
    const void *task_src,
    size_t size)
{
    uint8_t *to = dst;
    const uint8_t *from = task_src;

    if (task_memory_is_trusted()) {
        task_memory_copy_own(dst, task_src, size);
        return;
    }
    for (; size >= sizeof(uint32_t); size -= sizeof(uint32_t)) {
        task_memory_store_own_word(to, task_memory_load_word(from));
        from += sizeof(uint32_t);
        to += sizeof(uint32_t);
    }
    for (; size > 0; size--) {
        *to++ = task_memory_load_byte(from++);
    }
}

FAST_CODE void task_memory_write(
    void *task_dst,
    const void *src,
    size_t size)
{
    uint8_t *to = task_dst;
    const uint8_t *from = src;

    if (task_memory_is_trusted()) {
        task_memory_copy_own(task_dst, src, size);
        return;
    }
    for (; size >= sizeof(uint32_t); size -= sizeof(uint32_t)) {
        task_memory_store_word(to, task_memory_load_own_word(from));
        from += sizeof(uint32_t);
        to += sizeof(uint32_t);
    }
    for (; size > 0; size--) {
        task_memory_store_byte(to++, *from++);
    }
}
