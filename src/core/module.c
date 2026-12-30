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

static int md_load_interface(
    const char *tag,
    pp_type_t type,
    if_handle_t *handle)
{
    char *const *pp_argv = cf_get_pp_config(tag);
    if (pp_argv == NULL) {
        cf_error("Unknown per %s", tag);
        return -1;
    }
    int pp_argc = strops_get_argc(pp_argv);

    if_header_t *iface = if_create(pp_argc, pp_argv, type);
    if (iface == NULL) {
        return -1;
    }
    return if_register(iface, iface->peripheral->decl->type, handle);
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
    md_list_t *list = NULL;
    size_t list_size = 0;
    int num_args = 0;
    int num_words; /* Of the arguments before a list, or of all */
    int least;
    int curarg;
    int i;

    /* A module without arguments has args NULL */
    while (md->args != NULL && md->args[num_args].name != NULL) {
        num_args++;
    }
    num_words = num_args;
    least = num_args;
    if (num_args > 0 && md->args[num_args - 1].mode >= MD_ARG_MODE_LIST) {
        num_words--;
        if (md->args[num_args - 1].mode == MD_ARG_MODE_LIST) {
            least--;
        }
        if (argc >= least) {
            list_size = sizeof(md_list_t) + sizeof(void *) * (argc - num_words);
        }
    }
    if (argc != least && list_size == 0) {
        /* Counts the words after `mod`, as cf_init() does for every instruction */
        cf_error("Args %d, need %d", argc + 2, least + 2);
        return -1;
    }

    /* First, so that a line that does not fit has claimed nothing */
    if (*md->storage_size + list_size + name_size > 0) {
        size_t size = *md->storage_size + list_size + name_size;
        if ((md->privileged ? rtos_alloc : rtos_alloc_stage)((void **) &memory, size) < 0) {
            return -1;
        }
        if (*md->storage_size > 0) {
            storage = memory;
        }
        if (list_size > 0) {
            /* Aligned: the storage of such a module holds a pointer to the list */
            list = (void *) &memory[*md->storage_size];
            list->count = argc - num_words;
            args[num_words].list = list;
        }
        /* The words of the line do not outlive the load of the line */
        if (name != NULL) {
            name = memcpy(&memory[*md->storage_size + list_size], name, name_size);
        }
    }

    for (curarg = 0; curarg < num_words; curarg++) {
        const md_arg_decl_t *argdecl = &md->args[curarg];
        if (argdecl->mode == MD_ARG_MODE_OPTIONAL && strops_cmp("-", argv[curarg]) == 0) {
            memset(&args[curarg], 0, sizeof(args[curarg])); /* NULL, or the handle of none */
        } else {
            switch (argdecl->type) {
            case MD_ARG_TYPE_PERIPHERAL:
                if (md_load_interface(argv[curarg], argdecl->subtype, &args[curarg].iface) < 0) {
                    return -1;
                }
                break;

            case MD_ARG_TYPE_SCHEDULER:
                args[curarg].sched = sc_get(argv[curarg]);
                if (args[curarg].sched == NULL) {
                    cf_error("Unknown sch %s", argv[curarg]);
                    return -1;
                }
                if (!argdecl->any_stage && !sc_is_of_stage(args[curarg].sched)) {
                    cf_error("Sch %s of other stage", argv[curarg]);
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

    for (i = 0; list != NULL && i < list->count; i++) {
        if (lk_request(argv[num_words + i], md->args[num_words].subtype, (const void **) &list->in[i]) < 0) {
            cf_error("Cannot init %s", md->name);
            return -1;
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
