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

#include "core/module.h"
#include "core/config.h"
#include "core/interface.h"
#include "core/scheduler.h"
#include "core/link.h"
#include "integration/rtos.h"
#include "lib/strops.h"

/* Generated per target from the module descriptions (builddef/lib/moddesc/) */
#include "module_index.h"

#include <stddef.h>
#include <string.h>

static if_header_t *md_load_interface(
    const char *tag,
    pp_type_t type)
{
    char *const *pp_argv = cf_get_pp_config(tag);
    if (pp_argv == NULL) {
        cf_error("Unknown per %s", tag);
        return NULL;
    }
    int pp_argc = strops_get_argc(pp_argv);

    return if_create(pp_argc, pp_argv, type);
}

static int md_init_mod(
    const md_decl_t *md,
    const char *name,
    int argc,
    char **argv)
{
    md_arg_t args[MD_MAX_ARGS];
    size_t name_size = (name != NULL) ? strlen(name) + 1 : 0;
    char *memory;
    void *storage = NULL;
    int num_args = 0;
    int curarg;

    /* A module without arguments has args NULL */
    while (md->args != NULL && md->args[num_args].name != NULL) {
        num_args++;
    }
    if (argc != num_args) {
        /* Counts the words after `mod`, as cf_init() does for every instruction */
        cf_error("Args %d, need %d", argc + 2, num_args + 2);
        return -1;
    }

    /* First, so that a line that does not fit has claimed nothing */
    if (*md->storage_size + name_size > 0) {
        if (rtos_alloc((void **) &memory, *md->storage_size + name_size) < 0) {
            return -1;
        }
        if (*md->storage_size > 0) {
            storage = memory;
        }
        /* The words of the line do not outlive the load of the line */
        if (name != NULL) {
            name = memcpy(&memory[*md->storage_size], name, name_size);
        }
    }

    for (curarg = 0; curarg < argc; curarg++) {
        const md_arg_decl_t *argdecl = &md->args[curarg];
        if (argdecl->mode == MD_ARG_MODE_OPTIONAL && strops_cmp("-", argv[curarg]) == 0) {
            args[curarg].iface = NULL; /* Union, all optionals are pointers, everything will be NULL */
        } else {
            switch (argdecl->type) {
            case MD_ARG_TYPE_PERIPHERAL:
                args[curarg].iface = md_load_interface(argv[curarg], argdecl->subtype);
                if (args[curarg].iface == NULL) {
                    return -1;
                }
                break;

            case MD_ARG_TYPE_SCHEDULER:
                args[curarg].sched = sc_get(argv[curarg]);
                if (args[curarg].sched == NULL) {
                    cf_error("Unknown sch %s", argv[curarg]);
                    return -1;
                }
                break;

            case MD_ARG_TYPE_LINK:
                args[curarg].name = argv[curarg];
                break;

            case MD_ARG_TYPE_STRING:
                args[curarg].name = argv[curarg];
                break;

            case MD_ARG_TYPE_CONST:
                /* A pointer to the union points to each member: const_float, const_int or const_bool */
                if (cf_parse_value(argdecl->subtype, argv[curarg], &args[curarg]) < 0) {
                    return -1;
                }
                break;
            }
        }
    }

    if (md->init(md, name, args, storage) < 0) {
        cf_error("Cannot init %s", md->name);
        return -1;
    }
    return 0;
}

int md_init(
    const char *mdname,
    const char *name,
    int argc,
    char **argv)
{
    int i;
    for (i = 0; i < module_index_count; i++) {
        if (strops_cmp(module_index[i]->name, mdname) == 0) {
            return md_init_mod(module_index[i], name, argc, argv);
        }
    }
    cf_error("Unknown type %s", mdname);
    return -1;
}

const md_decl_t *md_get_decl_by_id(
    int index)
{
    if (index < 0 || index >= module_index_count) {
        return NULL;
    }
    return module_index[index];
}

int md_get_decl_count(
    void)
{
    return module_index_count;
}
