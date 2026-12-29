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

#include "tinyprintf.h"

#define LOG_QUEUE_LEN 8

static void log_task(void *storage);

static log_output_t *log_outputs;
static rtos_queue_t log_queue;
static log_line_t log_queue_items[LOG_QUEUE_LEN];

void log_init(
    void)
{
    log_outputs = NULL;

    rtos_queue_init(&log_queue, log_queue_items, LOG_QUEUE_LEN, sizeof(log_line_t));

    RTOS_TASK_SYSTEM(LOG, NULL, log_task, NULL);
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

static bool log_vsend(
    rtos_tick_t timeout,
    const char *fmt,
    va_list ap)
{
    log_line_t log_line;

    log_begin_line(&log_line);
    tfp_vsnprintf(log_line.buffer, sizeof(log_line.buffer), fmt, ap);
    return rtos_queue_send(&log_queue, &log_line, timeout);
}

void log_println(
    const char *fmt,
    ...)
{
    va_list ap;

    va_start(ap, fmt);
    log_vsend(RTOS_WAIT_FOREVER, fmt, ap);
    va_end(ap);
}

bool log_try_println(
    const char *fmt,
    ...)
{
    va_list ap;
    bool queued;

    va_start(ap, fmt);
    queued = log_vsend(0, fmt, ap);
    va_end(ap);
    return queued;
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

void log_finish_line(
    log_line_t *log_line)
{
    rtos_queue_send(&log_queue, log_line, RTOS_WAIT_FOREVER);
}

static void log_task(
    void *storage)
{
    log_line_t log_line;
    log_output_t *output;
    for (;;) {
        if (rtos_queue_receive(&log_queue, &log_line, RTOS_WAIT_FOREVER)) {
            for (output = log_outputs; output != NULL; output = output->next) {
                output->handler(log_line.task, log_line.tick, log_line.buffer, output->storage);
            }
        }
    }
}
