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

/**
 * Loads a configuration file and the files it includes
 *
 * Each executed line is added to the config digest (identity_config_line()). Loading stops at the first rejected line,
 * which is logged with file, line and reason, and recorded as the load status (identity_load_stop_config()). Fixes the
 * set of parameters (param_fix()) at the end, or at the rejected line before its load status.
 *
 * @return 0, or -1 after a rejected line
 */
int cf_init(
    const char *path);

/**
 * Looks up the words of a `per` line after its tag: the peripheral instance, then one resource per slot, terminated
 * by NULL
 */
char *const *cf_get_pp_config(
    const char *tag);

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
 * Parses a word of a configuration line as a value of a link type
 *
 * @param value receives a float, int32_t or bool, by type
 * @return 0, or -1 after reporting the reason with cf_error()
 */
int cf_parse_value(
    lk_type_t type,
    const char *word,
    void *value);
