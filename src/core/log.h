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

#include "integration/rtos.h"

#include <stdbool.h>

#define LOG_MAX_LEN 80

typedef struct log_line_s log_line_t;

typedef void (*log_handler_t)(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage);

struct log_line_s {
    rtos_task_t *task;
    rtos_tick_t tick;
    int len;
    char buffer[LOG_MAX_LEN + 1];
};

/**
 * An output of the log, a field of the storage of the module; written by log_register()
 */
typedef struct log_output_s log_output_t;

struct log_output_s {
    log_output_t *next;
    log_handler_t handler;
    void *storage;
};

void log_init(void);

/**
 * Adds an output, whose handler the log task calls for each line from then on
 *
 * @param output in memory that is never freed
 */
void log_register(
    log_output_t *output,
    log_handler_t handler,
    void *storage);

void log_println(
    const char *fmt,
    ...);

/**
 * Queues one line as log_println() does, without waiting for room in the queue
 *
 * For callers that must not block, such as the clients of a schedule: log_println() waits until the log task takes a
 * line, which a slow output, such as a USB port that the host does not read, delays.
 *
 * @return true if queued, false if the queue was full and the line is dropped
 */
bool log_try_println(
    const char *fmt,
    ...);

void log_begin_line(log_line_t *log_line);

void log_printf(
    log_line_t *log_line,
    const char *fmt,
    ...);

void log_finish_line(log_line_t *log_line);
