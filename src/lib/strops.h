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

#include <stdint.h>

int strops_cmp(
    const char *word,
    const char *line);

int strops_line_copy(
    char *dst,
    int dst_len,
    const char **ptr);

/**
 * Copies a string into memory of its own
 *
 * @return 0, or -1 when it does not fit; target is then unchanged
 */
__attribute__((warn_unused_result)) int strops_dup(
    const char **target,
    const char *source);

/**
 * Parses a decimal integer, optionally negative
 *
 * @return 0, or -1 for a word that is not an integer in the range of int32_t
 */
int strops_parse_int(
    const char *word,
    int32_t *value);

/**
 * Parses a decimal number with an optional fraction, such as -1.25, .5 or 3., to the nearest float, ties to even
 *
 * Digits only, no exponent and no '+'. "-0" gives -0.0f. value is written only on success.
 *
 * @return 0, or -1 for a word that is not a number or that rounds beyond FLT_MAX
 */
int strops_parse_float(
    const char *word,
    float *value);

/**
 * Copies a list of words, terminated by NULL, into one block of memory
 *
 * @return 0, or -1 when it does not fit; target is then unchanged
 */
__attribute__((warn_unused_result)) int strops_argv_dup(
    char ***target,
    char *const *argv);

int strops_get_argc(char *const *argv);

/**
 * Splits a line in place into words, separated by spaces; double quotes anywhere in a word enclose spaces and are dropped, as in a shell
 *
 * @param argv receives the words and a terminating NULL, so it holds max_argc + 1 entries
 * @return number of words, or -1 for a line of more than max_argc words
 */
int strops_split_argv(
    char *src,
    char **argv,
    int max_argc);
