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
 * `nodeflight --modules`: prints the module declarations (MD_DECL) of the
 * build and exits, before main() and the RTOS start. The build compares the
 * output with the module descriptions (builddef/lib/moddesc/,
 * docs/module_descriptions.md).
 *
 * main() is shared with the STM32 targets, which take no arguments, so the
 * option is read in a constructor: glibc passes argc and argv to the
 * functions of .init_array of the program. The tables of modules are
 * relocated by then.
 *
 * One line per item, fields separated by one space:
 *
 *   module <name>
 *   arg <name> <mode> <kind> <type>
 *   output <name> <type>
 *
 * The lines of a module follow its `module` line, arguments in declaration
 * order, then outputs in declaration order. <mode> is `normal` or
 * `optional`. <kind> and <type> use the names of the description format;
 * <type> is `-` for a string argument.
 */

#include "core/module.h"
#include "core/peripheral.h"
#include "core/scheduler.h"
#include "core/link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MODULE_LIST_OPTION "--modules"

/*
 * The switches have no default, so -Wswitch fails the build when an enum
 * gains a value without a name here. The return after each switch covers
 * values outside the enum.
 */

static const char *module_list_mode_name(
    md_arg_mode_t mode)
{
    switch (mode) {
    case MD_ARG_MODE_NORMAL:
        return "normal";
    case MD_ARG_MODE_OPTIONAL:
        return "optional";
    }
    return "?";
}

static const char *module_list_kind_name(
    md_arg_type_t type)
{
    switch (type) {
    case MD_ARG_TYPE_PERIPHERAL:
        return "peripheral";
    case MD_ARG_TYPE_SCHEDULER:
        return "scheduler";
    case MD_ARG_TYPE_LINK:
        return "link";
    case MD_ARG_TYPE_STRING:
        return "string";
    case MD_ARG_TYPE_CONST:
        return "const";
    }
    return "?";
}

static const char *module_list_pp_name(
    pp_type_t type)
{
    switch (type) {
    case PP_NONE:
        return "any";
    case PP_GPIO:
        return "gpio";
    case PP_SERIAL:
        return "serial";
    case PP_PWM:
        return "pwm";
    case PP_SPI:
        return "spi";
    }
    return "?";
}

static const char *module_list_dir_name(
    sc_dir_t dir)
{
    switch (dir) {
    case SC_DIR_IN:
        return "in";
    case SC_DIR_OUT:
        return "out";
    }
    return "?";
}

static const char *module_list_lk_name(
    lk_type_t type)
{
    switch (type) {
    case LK_TYPE_NULL:
        return "null";
    case LK_TYPE_FLOAT:
        return "float";
    case LK_TYPE_BOOL:
        return "bool";
    case LK_TYPE_INT:
        return "int";
    }
    return "?";
}

/* The meaning of the subtype depends on the kind, see md_arg_decl_t */
static const char *module_list_type_name(
    const md_arg_decl_t *arg)
{
    switch (arg->type) {
    case MD_ARG_TYPE_PERIPHERAL:
        return module_list_pp_name(arg->subtype);
    case MD_ARG_TYPE_SCHEDULER:
        return module_list_dir_name(arg->subtype);
    case MD_ARG_TYPE_LINK:
    case MD_ARG_TYPE_CONST:
        return module_list_lk_name(arg->subtype);
    case MD_ARG_TYPE_STRING:
        return "-";
    }
    return "?";
}

static void module_list_print(
    void)
{
    const md_decl_t *md;
    const md_arg_decl_t *arg;
    const lk_named_type_t *out;
    int count;
    int i;

    count = md_get_decl_count();
    for (i = 0; i < count; i++) {
        md = md_get_decl_by_id(i);
        printf("module %s\n", md->name);
        for (arg = md->args; arg != NULL && arg->name != NULL; arg++) {
            printf("arg %s %s %s %s\n",
                arg->name,
                module_list_mode_name(arg->mode),
                module_list_kind_name(arg->type),
                module_list_type_name(arg));
        }
        for (out = md->outputs; out != NULL && out->name != NULL; out++) {
            printf("output %s %s\n", out->name, module_list_lk_name(out->type));
        }
    }
}

__attribute__((constructor))
static void module_list_main(
    int argc,
    char **argv)
{
    if (argc == 2 && strcmp(argv[1], MODULE_LIST_OPTION) == 0) {
        module_list_print();
        exit(fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE);
    }
}
