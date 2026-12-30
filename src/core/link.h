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

typedef struct lk_named_type_s lk_named_type_t;
typedef struct md_decl_s md_decl_t;

typedef enum lk_type_s {
    LK_TYPE_NULL = 0,
    LK_TYPE_FLOAT,
    LK_TYPE_BOOL,
    LK_TYPE_INT,
    /* arming_permit_t (lib/arming.h). Of module outputs only: no constant and no parameter has it, and it has no value
     * that a host reads. lib/arming.h checks it, nothing else reads it. */
    LK_TYPE_ARMING,
    /* heartbeat_t (lib/heartbeat.h). Of module outputs only and without a value, as LK_TYPE_ARMING. The two types do
     * not connect: a heartbeat arms nothing, and a permit is no heartbeat */
    LK_TYPE_HEARTBEAT,
    /* The type of a vector of floats is LK_TYPE_FLOAT_VECTOR(size). The size is part of the type, so vectors of two
     * sizes do not connect. Of module outputs only, as LK_TYPE_ARMING. The values are those of NFCP, one byte */
    LK_TYPE_FLOAT_VECTOR_BASE = 0x80,
    LK_TYPE_FLOAT_VECTOR_LAST = 0x90
} lk_type_t;

/** Type of a link to size floats, 2 to 16, in consecutive storage */
#define LK_TYPE_FLOAT_VECTOR(size) ((lk_type_t) (LK_TYPE_FLOAT_VECTOR_BASE + (size)))

struct lk_named_type_s {
    const char *name;
    lk_type_t type;
};

#define LK_NULL_TYPE {.name = NULL, .type = LK_TYPE_NULL}

/**
 * Initializes the link registry
 */
void lk_init(void);

/**
 * Resolves the links requested since the last call to pointers into the
 * storage of their sources
 *
 * Runs at the end of each configuration stage, so a link resolves to a source
 * of its own stage or of an earlier one. Logs each link that has no registered
 * source, or whose type differs from the request.
 *
 * @param reason receives the error of the first link that fails,
 *               IDENTITY_REASON_SIZE bytes (core/identity.h)
 * @return 0 on success, negative on error
 */
int lk_connect(char *reason);

/**
 * Registers the outputs of a module instance as link sources
 *
 * The outputs are named <name>.<output>, where <output> is the name of the
 * corresponding entry of md->outputs. Takes one pointer argument per entry of
 * md->outputs, in declaration order.
 *
 * @param md declaration of the module, gives the output names and types
 * @param name name of the module instance, which outlives it
 * @return 0 on success, negative on error
 */
__attribute__((warn_unused_result)) int lk_register(
    const md_decl_t *md,
    const char *name,
    ...);

/**
 * Requests a link, resolved by lk_connect(), or a parameter, resolved at once
 *
 * @<param> names the parameter of a `var` line before the request; target receives a pointer to its value.
 *
 * @param name name of the link, as <module>.<output>, or @<param>; copied
 * @param type expected type of the link
 * @param target receives the pointer to the source storage in lk_connect(); points to const, since only the source writes
 *               its value
 * @return 0 on success, negative on error
 */
__attribute__((warn_unused_result)) int lk_request(
    const char *name,
    lk_type_t type,
    const void **target);

/**
 * Looks up a module output, as <module>.<output>, or a parameter, as @<param>
 *
 * For links chosen at run time. Other tasks than the loader call it once the load has ended, complete or stopped
 * (identity_get_load_state()): the loader registers sources and parameters without a lock until then. The outputs of a
 * stage that did not start are found too.
 *
 * @param type receives the type of the value; unchanged for an unknown name
 * @return the storage of the value, float *, bool *, int32_t *, arming_permit_t * or heartbeat_t * by the type, float *
 *         to the first element of a vector,
 *         valid for the life time of the firmware;
 *         NULL for an unknown name
 */
const void *lk_find(
    const char *name,
    lk_type_t *type);
