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

#include <stdbool.h>
#include <stdint.h>

/**
 * A parameter, defined by a `var` line
 *
 * The current value is one word (float, int32_t or bool, by the type), stored in place: a module reads it through a
 * pointer, like a link, and a write replaces it with one store, without synchronization.
 */
typedef struct param_s param_t;

void param_init(
    void);

/**
 * Defines a parameter from the words of a `var` line after `var`: name, type, value, and for float and int
 * optionally min and max
 *
 * A number without min and max has the limits of its type as range.
 *
 * @return 0, or -1 after reporting the reason with cf_error()
 */
int param_define(
    int argc,
    char *const *argv);

/**
 * Looks up a parameter by name
 *
 * @return the parameter, or NULL for an unknown name
 */
param_t *param_get(
    const char *name);

/**
 * Returns the type of a parameter: LK_TYPE_FLOAT, LK_TYPE_INT or LK_TYPE_BOOL
 */
lk_type_t param_get_type(
    const param_t *param);

/**
 * Returns a pointer to the current value: float *, int32_t * or bool *, by the type
 *
 * The value stays in place for the life time of the firmware.
 */
void *param_get_value_ptr(
    param_t *param);

/**
 * Writes the current value of a float parameter
 *
 * Writers are not synchronized with each other; a single task writes parameters.
 *
 * @return 0, or -1 for a parameter of another type or a value outside its range, which leaves the value unchanged
 */
int param_set_float(
    param_t *param,
    float value);

/**
 * Writes the current value of an int parameter, as param_set_float()
 */
int param_set_int(
    param_t *param,
    int32_t value);

/**
 * Writes the current value of a bool parameter, as param_set_float()
 */
int param_set_bool(
    param_t *param,
    bool value);

/**
 * Returns the number of accepted writes since boot, over all parameters
 *
 * The values of the `var` lines do not count.
 */
uint32_t param_get_change_count(
    void);
