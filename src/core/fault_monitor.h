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

/*
 * Fault monitoring: tells the pilot and the log what is wrong in every configuration. Nothing acts on a fault.
 *
 * A part registers each of its faults during the load, and reports each occurrence. All else happens in the task of the
 * fault monitoring. It writes to the log, and to a storage if a module has set a writer. It depends only on the log.
 */

/** A fault of one instance, such as the lost bytes of one serial port */
typedef struct fault_monitor_s fault_monitor_t;

/**
 * Writes one line to a storage. The task of the fault monitoring calls it, so it may wait for the storage
 *
 * @return false if the line is not stored. Its occurrences come again in a later line
 */
typedef bool (*fault_monitor_writer_t)(
    const char *line,
    void *storage);

/**
 * Starts the fault monitoring, after log_init()
 */
void fault_monitor_init(void);

/**
 * Registers a fault, only during the load
 *
 * @param type such as "serial.lost"
 * @param name of the instance, such as "usart3". Both stay in memory that is never freed
 * @return the handle, or NULL if the memory is full, after reporting it as rtos_alloc()
 */
__attribute__((warn_unused_result)) fault_monitor_t *fault_monitor_register(
    const char *type,
    const char *name);

/**
 * Reports one occurrence, from any task or interrupt. Never waits: it is one atomic addition
 */
void fault_monitor_report(fault_monitor_t *fault);

/**
 * Sets the writer to a storage, only during the load. It also gets the faults from before
 *
 * @return false if there is one already
 */
__attribute__((warn_unused_result)) bool fault_monitor_set_writer(
    fault_monitor_writer_t writer,
    void *storage);
