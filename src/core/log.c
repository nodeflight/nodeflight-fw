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

#include <stdarg.h>

#include "core/log.h"

#include "integration/task_memory.h"

#include "tinyprintf.h"

#ifdef LOG_WAIT_CHECK
#include <stdio.h>
#include <stdlib.h>
#endif

/*
 * The longest time to the report of a dropped line that no other line follows. A task can be interrupted between the
 * full queue and the count, while the log task empties the queue and finds nothing to report.
 */
#define LOG_REPORT_MS 1000

static void log_task(void *storage);

static log_output_t *log_outputs;
static rtos_core_queue_t log_queue;
static log_line_t log_queue_items[LOG_QUEUE_LEN];

/* Lines dropped since the start, by any task. It wraps: only the difference to the last report counts. Not static for
 * the unit test of the wrap */
rtos_atomic_u32_t logs_dropped;
/* logs_dropped at the last report, of the log task only */
static uint32_t logs_dropped_last;

#ifdef LOG_WAIT_CHECK
/* The only task that may wait for the log. Not static for the unit tests, which wait in tasks of their own */
rtos_task_t *log_waiter;
#endif

void log_init(
    void)
{
    log_outputs = NULL;

    rtos_core_queue_init(&log_queue, log_queue_items, LOG_QUEUE_LEN, sizeof(log_line_t));

    RTOS_TASK_SYSTEM(LOG, NULL, log_task, NULL);
#ifdef LOG_WAIT_CHECK
    log_waiter = rtos_task_current();
#endif
}

void log_register(
    log_output_t *output,
    log_handler_t handler,
    void *storage)
{
    output->handler = handler;
    output->storage = storage;

    /* Don't make it more complicated that it is for a simple task like swapping a pointer */
    rtos_critical_enter();
    output->next = log_outputs;
    log_outputs = output;
    rtos_critical_exit();
}

static bool log_send(
    const log_line_t *log_line,
    rtos_tick_t timeout)
{
#ifdef LOG_WAIT_CHECK
    /* Also with room in the queue: a call that waits only sometimes would pass most tests */
    if (timeout != 0 && log_line->task != log_waiter) {
        fprintf(
            stderr, "[log error]: Waiting log call in task %s: %s\n", rtos_task_name(log_line->task), log_line->buffer);
        abort();
    }
#endif
    return rtos_core_queue_send(&log_queue, log_line, timeout);
}

static void log_send_counted(
    const log_line_t *log_line)
{
    if (!log_send(log_line, 0)) {
        rtos_atomic_u32_add(&logs_dropped, 1);
    }
}

/* Not inline: the copy would take the stack of every task that logs */
static __attribute__((noinline)) void log_send_copy(
    const log_line_t *log_line)
{
    log_line_t copy;

    task_memory_read(&copy, log_line, sizeof(copy));
    /* The log task follows the pointer to the task, and reads the text up to its end */
    copy.task = rtos_task_current();
    copy.buffer[LOG_MAX_LEN] = '\0';
    log_send_counted(&copy);
}

void log_send_line(
    const log_line_t *log_line)
{
    if (gate_has_kernel_rights()) {
        log_send_line_kernel(log_line);
        return;
    }
    gate_call(GATE_LOG_SEND_LINE, (uintptr_t) log_line, 0, 0, 0);
}

void log_send_line_kernel(
    const log_line_t *log_line)
{
    if (task_memory_is_trusted()) {
        log_send_counted(log_line);
    } else {
        log_send_copy(log_line);
    }
}

void log_println(
    const char *fmt,
    ...)
{
    log_line_t log_line;
    va_list ap;

    log_begin_line(&log_line);
    va_start(ap, fmt);
    tfp_vsnprintf(log_line.buffer, sizeof(log_line.buffer), fmt, ap);
    va_end(ap);
    log_send_line(&log_line);
}

void log_synced_println(
    const char *fmt,
    ...)
{
    log_line_t log_line;
    va_list ap;

    log_begin_line(&log_line);
    va_start(ap, fmt);
    tfp_vsnprintf(log_line.buffer, sizeof(log_line.buffer), fmt, ap);
    va_end(ap);
    log_send(&log_line, RTOS_WAIT_FOREVER);
}

void log_begin_line(
    log_line_t *log_line)
{
    log_line->task = rtos_task_current();
    log_line->len = 0;
    log_line->tick = rtos_tick_count();
}

void log_printf(
    log_line_t *log_line,
    const char *fmt,
    ...)
{
    va_list ap;
    int len;

    if (log_line->len >= LOG_MAX_LEN) {
        return;
    }

    va_start(ap, fmt);
    len = tfp_vsnprintf(log_line->buffer + log_line->len, LOG_MAX_LEN - log_line->len + 1, fmt, ap);
    va_end(ap);

    if (len > LOG_MAX_LEN - log_line->len) {
        len = LOG_MAX_LEN - log_line->len;
    }
    log_line->len += len;
}

void log_synced_finish_line(
    log_line_t *log_line)
{
    log_send(log_line, RTOS_WAIT_FOREVER);
}

static void log_write_line(
    const log_line_t *log_line)
{
    log_output_t *output;

    for (output = log_outputs; output != NULL; output = output->next) {
        output->handler(log_line->task, log_line->tick, log_line->buffer, output->storage);
    }
}

static void log_report_dropped(
    log_line_t *log_line)
{
    uint32_t dropped = rtos_atomic_u32_load(&logs_dropped);

    if (dropped != logs_dropped_last) {
        log_begin_line(log_line);
        log_printf(log_line, "... dropped %lu messages", (unsigned long) (dropped - logs_dropped_last));
        logs_dropped_last = dropped;
        log_write_line(log_line);
    }
}

static void log_task(
    void *storage)
{
    log_line_t log_line;
    rtos_tick_t timeout;
    int i;

    for (;;) {
        /* A report per full queue at most: one per line would slow a burst down. It comes behind the lines that filled the
         * queue, and the one that an output held meanwhile */
        timeout = rtos_ms_to_ticks(LOG_REPORT_MS);
        for (i = 0; i <= LOG_QUEUE_LEN && rtos_core_queue_receive(&log_queue, &log_line, timeout); i++) {
            log_write_line(&log_line);
            timeout = 0;
        }
        log_report_dropped(&log_line);
    }
}
