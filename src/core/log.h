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
#include <stdint.h>

#define LOG_MAX_LEN 80

/** Lines that wait for the log task */
#define LOG_QUEUE_LEN 8

typedef struct log_line_s log_line_t;

typedef void (*log_handler_t)(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage);

struct log_line_s {
    rtos_task_t *task;
    rtos_tick_t tick;
    uint16_t len;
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

/**
 * Starts the log. Only the calling task may use the calls that wait, see log_synced_println()
 */
void log_init(void);

/**
 * Queues a line that is complete, as log_println() does
 */
void log_send_line(const log_line_t *log_line);

/** log_send_line() in the kernel, see integration/gate.h */
void log_send_line_kernel(const log_line_t *log_line);

/**
 * Adds an output, whose handler the log task calls for each line from then on
 *
 * @param output in memory that is never freed
 */
void log_register(
    log_output_t *output,
    log_handler_t handler,
    void *storage);

/**
 * Queues one line, and never waits: a full queue drops it
 *
 * The log shows the number of dropped lines, as "... dropped <n> messages", behind the lines that filled the queue.
 */
void log_println(
    const char *fmt,
    ...);

/**
 * Queues one line, and waits without limit for room in the queue
 *
 * Only where no schedule depends on the caller: the load and the monitoring of the tasks. The wait lasts as long as an
 * output of the log takes, such as a USB port that the host does not read.
 *
 * On the host, a call from another task than that of log_init() ends the program with an error. A device waits: an end in
 * flight would be worse.
 */
void log_synced_println(
    const char *fmt,
    ...);

void log_begin_line(log_line_t *log_line);

void log_printf(
    log_line_t *log_line,
    const char *fmt,
    ...);

/**
 * Queues the line, and waits as log_synced_println() does
 */
void log_synced_finish_line(log_line_t *log_line);
