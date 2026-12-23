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
#include "lib/sha256.h"

#include <stdbool.h>
#include <stdint.h>

/* Longest parameter name, in bytes; a name is 1 to PARAM_NAME_MAX bytes of printable ASCII (0x21 to 0x7e) */
#define PARAM_NAME_MAX 64

/**
 * A parameter, defined by a `var` line
 *
 * The current value is one word (float, int32_t or bool, by the type), stored in place: a module reads it through a
 * pointer, like a link, and a write replaces it with one store, without synchronization. Writes of the same parameter
 * from several tasks leave the value of the last store.
 */
typedef struct param_s param_t;

/**
 * A value of a parameter: the member of its type
 */
typedef union param_value_u {
    float f;
    int32_t i;
    bool b;
} param_value_t;

void param_init(
    void);

/**
 * Defines a parameter from the words of a `var` line after `var`: name, type, value, and for float and int
 * optionally min and max
 *
 * A number without min and max has the limits of its type as range. The name is 1 to PARAM_NAME_MAX bytes of
 * printable ASCII. At most UINT16_MAX parameters are defined.
 *
 * @return 0, or -1 after reporting the reason with cf_error()
 */
int param_define(
    int argc,
    char *const *argv);

/**
 * Fixes the set of parameters at the end of the configuration files: builds the index in definition order and the
 * index sorted by name
 *
 * The first call counts; a later call changes nothing. The configuration loader calls it before the load state
 * leaves running (core/identity.h), so a task that sees another load state finds both indexes.
 */
void param_fix(
    void);

/**
 * Returns the number of parameters
 */
uint16_t param_get_count(
    void);

/**
 * Returns the parameter at index, in the order of the `var` lines, or NULL at or after the count
 *
 * Valid once the set is fixed (param_fix()).
 */
param_t *param_get_by_index(
    uint16_t index);

/**
 * Returns the name of the parameter at index, as param_get_by_index(); NULL at or after the count
 */
const char *param_get_name(
    uint16_t index);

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
 * Returns the current value
 */
param_value_t param_get_value(
    const param_t *param);

/**
 * Writes the limits of a parameter: the range of its `var` line, or the limits of its type; false and true for a bool
 */
void param_get_range(
    const param_t *param,
    param_value_t *min,
    param_value_t *max);

/**
 * Returns a value as its 32-bit pattern by type: the IEEE 754 binary32 bits of a float, the two's complement of an
 * int, 0 or 1 for a bool
 */
uint32_t param_value_to_word(
    lk_type_t type,
    param_value_t value);

/**
 * Writes the parameter digest: SHA-256 over the parameters sorted by name, each as its name, 0x00, its type
 * (lk_type_t) and its current value as param_value_to_word(), most significant byte first
 *
 * See docs/nfcp-specification.md section 7.6. Valid once the set is fixed (param_fix()).
 */
void param_get_digest(
    uint8_t digest[SHA256_SIZE]);

/**
 * Returns a pointer to the current value: float *, int32_t * or bool *, by the type
 *
 * The value stays in place for the life time of the firmware.
 */
void *param_get_value_ptr(
    param_t *param);

/**
 * Writes the current value, the member of type of value, and counts the write
 *
 * Several tasks may write, such as the tasks of two nfcp instances. The value store is one word and atomic. The change
 * counter increments atomically, so no write is lost from the count.
 *
 * @return 0, or -1 for a parameter of another type or a value outside its range, a float NaN included, which leaves
 *         the value unchanged
 */
int param_set_value(
    param_t *param,
    lk_type_t type,
    param_value_t value);

/**
 * Returns the number of accepted writes since boot, over all parameters
 *
 * The values of the `var` lines do not count.
 */
uint32_t param_get_change_count(
    void);
