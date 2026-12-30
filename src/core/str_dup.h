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
 * Copies of strings in memory from the heap
 */

#pragma once

/**
 * Copies a string into memory from the heap
 *
 * @return 0, or -1 when it does not fit; target is then unchanged
 */
__attribute__((warn_unused_result)) int str_dup(
    const char **target,
    const char *source);

/**
 * Copies a list of strings, terminated by NULL, into one block of memory from the heap
 *
 * @return 0, or -1 when it does not fit; target is then unchanged
 */
__attribute__((warn_unused_result)) int str_dup_argv(
    char ***target,
    char *const *argv);
