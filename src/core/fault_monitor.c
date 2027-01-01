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

#include "core/fault_monitor.h"

#include "core/log.h"
#include "integration/rtos.h"

#include "tinyprintf.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define FAULT_MONITOR_POLL_MS 100
/* The least time between two lines of a fault, and from a refused line to the next try */
#define FAULT_MONITOR_LINE_MS 10000

/* What the log or the writer has of a fault. Of the task only */
typedef struct fault_monitor_output_s {
    /* The occurrences in the lines so far */
    uint32_t count;
    rtos_tick_t last;
} fault_monitor_output_t;

struct fault_monitor_s {
    /* First, for the unit test of the wrap. It wraps: only differences count */
    rtos_atomic_u32_t count;
    const char *type;
    const char *name;
    fault_monitor_output_t log;
    fault_monitor_output_t storage;
    fault_monitor_t *next;
};

typedef enum fault_monitor_writer_state_e {
    /* The first line is always the start, so that a start without a fault leaves a trace too */
    FAULT_MONITOR_WRITER_START = 0,
    FAULT_MONITOR_WRITER_RUNNING
} fault_monitor_writer_state_t;

static fault_monitor_t *fault_monitor_first;
static fault_monitor_t **fault_monitor_end = &fault_monitor_first;

/* Set last, after its storage */
static volatile fault_monitor_writer_t fault_monitor_writer;
static void *fault_monitor_writer_storage;

static void fault_monitor_task(void *storage);

void fault_monitor_init(
    void)
{
    RTOS_TASK_SYSTEM(FAULT_MONITOR, NULL, fault_monitor_task, NULL);
}

fault_monitor_t *fault_monitor_register(
    const char *type,
    const char *name)
{
    const rtos_tick_t last = rtos_tick_count() - rtos_ms_to_ticks(FAULT_MONITOR_LINE_MS);
    fault_monitor_t *fault;

    if (rtos_alloc((void **) &fault, sizeof(*fault)) < 0) {
        return NULL;
    }
    fault->type = type;
    fault->name = name;
    fault->log.last = last;
    fault->storage.last = last;

    /* The task walks the list meanwhile: the fault is complete before it is linked in */
    rtos_compiler_barrier();
    *(fault_monitor_t *volatile *) fault_monitor_end = fault;
    fault_monitor_end = &fault->next;
    return fault;
}

void fault_monitor_report(
    fault_monitor_t *fault)
{
    rtos_atomic_u32_add(&fault->count, 1);
}

bool fault_monitor_set_writer(
    fault_monitor_writer_t writer,
    void *storage)
{
    if (fault_monitor_writer != NULL) {
        return false;
    }
    fault_monitor_writer_storage = storage;
    rtos_compiler_barrier();
    fault_monitor_writer = writer;
    return true;
}

/* Only for the unit tests of the parts that report, which declare it in test_fault.h. The firmware does not contain it */
uint32_t fault_monitor_test_count(
    const char *type,
    const char *name)
{
    const fault_monitor_t *fault;

    for (fault = fault_monitor_first; fault != NULL; fault = fault->next) {
        if (strcmp(fault->type, type) == 0 && strcmp(fault->name, name) == 0) {
            return rtos_atomic_u32_load(&fault->count);
        }
    }
    return UINT32_MAX;
}

uint32_t fault_monitor_test_total(
    void)
{
    const fault_monitor_t *fault;
    uint32_t total = 0;

    for (fault = fault_monitor_first; fault != NULL; fault = fault->next) {
        total += rtos_atomic_u32_load(&fault->count);
    }
    return total;
}

/**
 * Formats the line of a fault for an output
 *
 * @param count receives the occurrences that the output has with the line
 * @return false if no line is due
 */
static bool fault_monitor_get_line(
    const fault_monitor_t *fault,
    const fault_monitor_output_t *output,
    char line[LOG_MAX_LEN + 1],
    uint32_t *count)
{
    *count = rtos_atomic_u32_load(&fault->count);
    if (*count == output->count || rtos_tick_count() - output->last < rtos_ms_to_ticks(FAULT_MONITOR_LINE_MS)) {
        return false;
    }
    tfp_snprintf(
        line, LOG_MAX_LEN + 1, "%s %s x%lu", fault->type, fault->name, (unsigned long) (*count - output->count));
    return true;
}

static void fault_monitor_log(
    void)
{
    char line[LOG_MAX_LEN + 1];
    fault_monitor_t *fault;
    uint32_t count;

    for (fault = fault_monitor_first; fault != NULL; fault = fault->next) {
        if (fault_monitor_get_line(fault, &fault->log, line, &count)) {
            log_println("[fault]: %s", line);
            fault->log = (fault_monitor_output_t) {.count = count, .last = rtos_tick_count()};
        }
    }
}

/**
 * Hands the lines that are due to the writer, up to the first one that it refuses
 *
 * @return false if it refused one
 */
static bool fault_monitor_store(
    fault_monitor_writer_state_t *state)
{
    char line[LOG_MAX_LEN + 1];
    fault_monitor_t *fault;
    uint32_t count;

    if (*state == FAULT_MONITOR_WRITER_START) {
        if (!fault_monitor_writer("start", fault_monitor_writer_storage)) {
            return false;
        }
        *state = FAULT_MONITOR_WRITER_RUNNING;
    }
    for (fault = fault_monitor_first; fault != NULL; fault = fault->next) {
        if (fault_monitor_get_line(fault, &fault->storage, line, &count)) {
            if (!fault_monitor_writer(line, fault_monitor_writer_storage)) {
                return false;
            }
            fault->storage = (fault_monitor_output_t) {.count = count, .last = rtos_tick_count()};
        }
    }
    return true;
}

static void fault_monitor_task(
    void *storage)
{
    fault_monitor_writer_state_t state = FAULT_MONITOR_WRITER_START;
    rtos_tick_t refused = rtos_tick_count() - rtos_ms_to_ticks(FAULT_MONITOR_LINE_MS);

    for (;;) {
        fault_monitor_log();
        /* A missing card can hold the task for up to 1 s: after a refused line, all lines wait */
        if (fault_monitor_writer != NULL && rtos_tick_count() - refused >= rtos_ms_to_ticks(FAULT_MONITOR_LINE_MS) &&
            !fault_monitor_store(&state)) {
            refused = rtos_tick_count();
        }
        rtos_delay(rtos_ms_to_ticks(FAULT_MONITOR_POLL_MS));
    }
}
