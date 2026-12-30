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

#include "core/str_dup.h"

#include "integration/rtos.h"
#include "lib/strops.h"

#include <stddef.h>
#include <string.h>

int str_dup(
    const char **target,
    const char *source)
{
    size_t size = strlen(source) + 1;
    char *dest;

    if (rtos_alloc((void **) &dest, size) < 0) {
        return -1;
    }
    memcpy(dest, source, size);
    *target = dest;
    return 0;
}

int str_dup_argv(
    char ***target,
    char *const *argv)
{
    int argc = strops_get_argc(argv);
    size_t size = sizeof(char *) * (argc + 1);
    char **out_argv;
    char *out_buf;
    size_t len;
    int i;

    for (i = 0; i < argc; i++) {
        size += strlen(argv[i]) + 1;
    }
    if (rtos_alloc((void **) &out_argv, size) < 0) {
        return -1;
    }

    /* The strings are behind the pointers, whose last one is NULL already */
    out_buf = (char *) &out_argv[argc + 1];
    for (i = 0; i < argc; i++) {
        len = strlen(argv[i]) + 1;
        out_argv[i] = memcpy(out_buf, argv[i], len);
        out_buf += len;
    }
    *target = out_argv;
    return 0;
}
