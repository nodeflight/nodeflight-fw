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

#include "core/link.h"

#include <stdint.h>

/**
 * Prepares the loader, once: from here on, a failed allocation is reported as a stop of the load, at line 0 of path
 *
 * Before everything else that allocates, such as the disk that the netlist is on. After identity_init() and
 * file_init().
 *
 * @return 0, or -1 after reporting too little memory
 */
__attribute__((warn_unused_result)) int cf_begin(const char *path);

/**
 * Loads a netlist and the files it includes, and starts each configuration stage at its end line
 *
 * The end of a stage connects its links (lk_connect()) and starts its schedules (sc_start()); a started stage keeps
 * running when a later line stops the load. Each executed line is added to the config digest (identity_config_line()).
 * Loading stops at the first rejected line, or at the end of a stage that fails to start. The line that causes the stop
 * is logged with file, line and reason, and recorded as the load status (identity_load_stop_config()). After the last
 * file, the load ends as complete (identity_load_complete()).
 *
 * A line that needs more memory than is left stops the load in the same way (rtos_alloc(), rtos_alloc_stage()).
 *
 * @return 0, or -1 after a stop
 */
int cf_init(const char *path);

/**
 * Looks up the words of a `per` line after its tag: the peripheral instance, then one resource per slot, terminated
 * by NULL
 */
char *const *cf_get_pp_config(const char *tag);

/**
 * Logs the rejection of the line being loaded, as `[config error]: <file>:<line>: <reason>`, and records it as the
 * load status
 *
 * A function in the load path calls it once before it returns a failure, so a rejected line logs its location and
 * reason in one line. A module may log details of its own before. Of several calls, the first sets the load status.
 */
void cf_error(
    const char *fmt,
    ...);

/**
 * As cf_error(), for an earlier line of the stage being loaded
 *
 * @param line of cf_get_line(), when that line was loaded
 */
void cf_error_at(
    uint32_t line,
    const char *fmt,
    ...);

/**
 * Returns the number of the line being loaded, for an error that only the end of the stage finds. Only the loader calls
 * it
 */
uint32_t cf_get_line(void);

/**
 * Parses a word of a configuration line as a value of a link type
 *
 * @param value receives a float, int32_t or bool, by type
 * @return 0, or -1 after reporting the reason with cf_error()
 */
int cf_parse_value(
    lk_type_t type,
    const char *word,
    void *value);
