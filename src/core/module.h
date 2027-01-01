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

typedef union md_arg_u md_arg_t;
typedef struct md_arg_decl_s md_arg_decl_t;
typedef struct md_decl_s md_decl_t;
typedef struct md_list_s md_list_t;

typedef enum md_arg_mode_s {
    MD_ARG_MODE_NORMAL,
    MD_ARG_MODE_OPTIONAL,
    /** The last argument, a link: takes the remaining words of the line, zero or more */
    MD_ARG_MODE_LIST,
    /** As MD_ARG_MODE_LIST, one or more */
    MD_ARG_MODE_LIST_NONEMPTY
} md_arg_mode_t;

typedef enum md_arg_type_s {
    MD_ARG_TYPE_PERIPHERAL,
    MD_ARG_TYPE_SCHEDULER,
    MD_ARG_TYPE_LINK,
    MD_ARG_TYPE_STRING,
    MD_ARG_TYPE_CONST
} md_arg_type_t;

#include "core/interface.h"
#include "core/scheduler.h"
#include "core/link.h"

#include <stdbool.h>
#include <stdint.h>

/**
 * The inputs of a list argument, as long lived as the storage of the instance
 */
struct md_list_s {
    uint16_t count;
    const void *in[]; /**< The value of each input, of the type of the argument; set before the first run */
};

union md_arg_u {
    if_handle_t iface;
    sc_t *sched;
    char *name;
    int32_t const_int;
    float const_float;
    bool const_bool;
    const md_list_t *list;
};

struct md_arg_decl_s {
    const char *name;
    md_arg_mode_t mode;
    md_arg_type_t type;
    uint8_t subtype; /** Depends on type */
    bool any_stage;  /**< A schedule of an earlier stage is accepted too */
};

/**
 * Initializes a module instance from the parsed arguments of a `mod` line
 *
 * The init function of each module is found by name: `<file>_<module>_init`, or `<file>_init` for the module named as its
 * file. `<file>_md.h`, generated from `<file>.nfmod`, declares it with this type, so the compiler checks its signature.
 *
 * @param md declaration of the module type
 * @param name instance name, valid as long as the storage, or NULL for an unnamed instance
 * @param args the arguments, in the order of the description; index them with the `<FILE>_..._ARG_<NAME>` constants of
 *             `<file>_md.h`. An optional argument given as `-` is zero (NULL).
 * @param storage zeroed memory of the size that MD_STORAGE() declares, never freed; NULL after MD_NO_STORAGE(). In the
 *                memory of the stage, or for a privileged module in that of the kernel
 * @return 0, or -1 on failure
 */
typedef int md_init_t(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage);

/**
 * Declares the type of the storage of a module instance, which the loader allocates; stands before the init function
 *
 * @param prefix the name of the init function without `_init`
 */
#define MD_STORAGE(prefix, type) const uint32_t prefix##_storage_size = sizeof(type)

/**
 * Declares a module type whose instances have no storage
 */
#define MD_NO_STORAGE(prefix) const uint32_t prefix##_storage_size = 0

/**
 * Declaration of a module type, generated from its description `<file>.nfmod` into `<file>_md.c`
 * (docs/module_description_format.md)
 */
struct md_decl_s {
    const char *name;
    const md_arg_decl_t *args;      /**< Terminated by an entry with name NULL; NULL for no arguments */
    const lk_named_type_t *outputs; /**< Terminated by LK_NULL_TYPE; NULL for no outputs */
    md_init_t *init;
    const uint32_t *storage_size; /**< From MD_STORAGE() or MD_NO_STORAGE() */
    bool privileged; /**< The storage is kernel memory: the firmware calls into it, or it serves several stages */
};

/**
 * Creates a module instance from the arguments of a `mod` line
 *
 * @param name instance name, or NULL for an unnamed instance
 * @return 0, or -1 after reporting the reason with cf_error()
 */
int md_init(
    const char *mdname,
    const char *name,
    int argc,
    char **argv);

const md_decl_t *md_get_decl_by_id(int index);

int md_get_decl_count(void);
