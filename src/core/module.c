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
#include "lib/strops.h"
#include "lib/varsection.h"

#include <stddef.h>

#define MD_MAX_ARGS 16

VARSECTION_ACCESS(md_decl_t, nf_module)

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
    int num_args = 0;
    int curarg;

    /* A module without MD_DECL_ARGS takes no arguments */
    while (md->args != NULL && md->args[num_args].name != NULL) {
        num_args++;
    }
    if (argc != num_args) {
        /* Counts the words after `mod`, as cf_init() does for every instruction */
        cf_error("Args %d, need %d", argc + 2, num_args + 2);
        return -1;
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
                switch (argdecl->subtype) {
                case LK_TYPE_INT:
                    if (strops_parse_int(argv[curarg], &args[curarg].const_int) < 0) {
                        cf_error("Bad int %s", argv[curarg]);
                        return -1;
                    }
                    break;

                case LK_TYPE_FLOAT:
                    if (strops_parse_float(argv[curarg], &args[curarg].const_float) < 0) {
                        cf_error("Bad float %s", argv[curarg]);
                        return -1;
                    }
                    break;

                case LK_TYPE_BOOL:
                    if (strops_cmp(argv[curarg], "true") == 0) {
                        args[curarg].const_int = 1;
                    } else if (strops_cmp(argv[curarg], "false") == 0) {
                        args[curarg].const_int = 0;
                    } else {
                        cf_error("Bad bool %s", argv[curarg]);
                        return -1;
                    }
                    break;
                }
                break;
            }
        }
    }

    if (md->init(md, name, args) < 0) {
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
    const md_decl_t *md;
    for (md = __nf_module_start; md < __nf_module_end; md++) {
        if (strops_cmp(md->name, mdname) == 0) {
            return md_init_mod(md, name, argc, argv);
        }
    }
    cf_error("Unknown type %s", mdname);
    return -1;
}

const md_decl_t *md_get_decl_by_id(
    int index)
{
    if (index < 0 || &__nf_module_start[index] >= __nf_module_end) {
        return NULL;
    }
    return &__nf_module_start[index];
}

int md_get_decl_count(
    void)
{
    return __nf_module_end - __nf_module_start;
}
