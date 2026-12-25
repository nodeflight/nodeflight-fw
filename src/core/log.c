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

#define LOG_QUEUE_LEN          8

typedef struct log_handler_node_s log_handler_node_t;

struct log_handler_node_s {
    log_handler_node_t *next;
    log_handler_t handler;
    void *storage;
};

static void log_task(
    void *storage);

static log_handler_node_t *log_handlers;
static rtos_queue_t *log_queue;

void log_init(
    void)
{
    log_handlers = NULL;

    log_queue = rtos_queue_create(LOG_QUEUE_LEN, sizeof(log_line_t));

    RTOS_TASK_SYSTEM(LOG, NULL, log_task, NULL);
}

void log_register(
    log_handler_t handler,
    void *storage)
{
    log_handler_node_t *new_handler;
    new_handler = rtos_malloc(sizeof(log_handler_node_t));
    new_handler->handler = handler;
    new_handler->storage = storage;

    /* Don't make it more complicated that it is for a simple task like swapping a pointer */
    rtos_critical_enter();
    new_handler->next = log_handlers;
    log_handlers = new_handler;
    rtos_critical_exit();
}

static bool log_vsend(
    rtos_tick_t timeout,
    const char *fmt,
    va_list ap)
{
    log_line_t log_line;

    log_begin_line(&log_line);
    tfp_vsnprintf(log_line.buffer, LOG_MAX_LEN, fmt, ap);
    return rtos_queue_send(log_queue, &log_line, timeout);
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
    rtos_queue_send(log_queue, log_line, RTOS_WAIT_FOREVER);
}

static void log_task(
    void *storage)
{
    log_line_t log_line;
    log_handler_node_t *handler;
    for (;;) {
        if (rtos_queue_receive(log_queue, &log_line, RTOS_WAIT_FOREVER)) {
            for (handler = log_handlers; handler != NULL; handler = handler->next) {
                handler->handler(log_line.task, log_line.tick, log_line.buffer, handler->storage);
            }
        }
    }
}
