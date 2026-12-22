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

#include "core/param.h"
#include "core/config.h"
#include "integration/rtos.h"
#include "lib/map.h"
#include "lib/strops.h"

#include <math.h>

typedef union param_value_u param_value_t;
typedef struct param_num_s param_num_t;

union param_value_u {
    float f;
    int32_t i;
    bool b;
};

/* A bool parameter is only this part */
struct param_s {
    lk_type_t type;
    param_value_t value;
};

/* A float or int parameter: the range follows the common part */
struct param_num_s {
    param_t head;
    param_value_t min;
    param_value_t max;
};

static const char *const param_type_names[] = {
    [LK_TYPE_FLOAT] = "float",
    [LK_TYPE_BOOL] = "bool",
    [LK_TYPE_INT] = "int"
};

/* Parameters by name; the map holds the name */
static map_t *param_table;

static uint32_t param_change_count;

/* NaN fails both comparisons, so it is outside every float range */
static bool param_in_range(
    const param_t *param,
    param_value_t value)
{
    const param_num_t *num = (const param_num_t *) param;

    switch (param->type) {
    case LK_TYPE_FLOAT:
        return value.f >= num->min.f && value.f <= num->max.f;
    case LK_TYPE_INT:
        return value.i >= num->min.i && value.i <= num->max.i;
    default:
        return true;
    }
}

static int param_set(
    param_t *param,
    lk_type_t type,
    param_value_t value)
{
    if (param->type != type || !param_in_range(param, value)) {
        return -1;
    }
    param->value = value;
    param_change_count++;
    return 0;
}

void param_init(
    void)
{
    param_table = map_create();
}

int param_define(
    int argc,
    char *const *argv)
{
    param_num_t def;
    param_value_t *const dest[] = {
        &def.head.value, &def.min, &def.max
    };
    param_t *param;
    lk_type_t type;
    int i;

    if (argc < 3) {
        cf_error("Args %d, need %d", argc, 3);
        return -1;
    }
    for (type = LK_TYPE_FLOAT; strops_cmp(param_type_names[type], argv[1]) != 0; type++) {
        if (type == LK_TYPE_INT) {
            cf_error("Unknown type %s", argv[1]);
            return -1;
        }
    }
    /* A bool has no range; a number takes both bounds or none */
    if (argc != 3 && (argc != 5 || type == LK_TYPE_BOOL)) {
        cf_error("Args %d, need %d", argc, type == LK_TYPE_BOOL ? 3 : 5);
        return -1;
    }
    if (map_get(param_table, argv[0]) != NULL) {
        cf_error("Dup var %s", argv[0]);
        return -1;
    }

    def.head.type = type;
    if (type == LK_TYPE_FLOAT) {
        def.min.f = -INFINITY;
        def.max.f = INFINITY;
    } else {
        def.min.i = INT32_MIN;
        def.max.i = INT32_MAX;
    }
    for (i = 2; i < argc; i++) {
        if (cf_parse_value(type, argv[i], dest[i - 2]) < 0) {
            return -1;
        }
    }
    /* A value inside the range also proves min <= max */
    if (!param_in_range(&def.head, def.head.value)) {
        cf_error("Range %s", argv[2]);
        return -1;
    }

    /* Allocated only for an accepted line: the heap never frees */
    if (type == LK_TYPE_BOOL) {
        param = rtos_malloc(sizeof(param_t));
        *param = def.head;
    } else {
        param_num_t *num = rtos_malloc(sizeof(param_num_t));
        *num = def;
        param = &num->head;
    }
    map_set(param_table, argv[0], param);
    return 0;
}

param_t *param_get(
    const char *name)
{
    return map_get(param_table, name);
}

lk_type_t param_get_type(
    const param_t *param)
{
    return param->type;
}

void *param_get_value_ptr(
    param_t *param)
{
    /* Points to every member of the union */
    return &param->value;
}

int param_set_float(
    param_t *param,
    float value)
{
    return param_set(param, LK_TYPE_FLOAT, (param_value_t) {.f = value});
}

int param_set_int(
    param_t *param,
    int32_t value)
{
    return param_set(param, LK_TYPE_INT, (param_value_t) {.i = value});
}

int param_set_bool(
    param_t *param,
    bool value)
{
    return param_set(param, LK_TYPE_BOOL, (param_value_t) {.b = value});
}

uint32_t param_get_change_count(
    void)
{
    return param_change_count;
}
