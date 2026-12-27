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
#include <string.h>

typedef struct param_num_s param_num_t;
typedef struct param_entry_s param_entry_t;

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
    [LK_TYPE_INT] = "int",
};

/* A parameter of the definition-order index, with the name the map holds */
struct param_entry_s {
    const char *name;
    param_t *param;
};

/* Parameters by name; the map holds the name */
static map_t *param_table;

static uint16_t param_count;

/*
 * The indexes, allocated by param_fix() once the count is final, as the heap never frees: the parameters in `var`
 * line order, and the positions in it sorted by name. NULL before param_fix().
 */
static param_entry_t *param_order;
static uint16_t *param_sorted;

static rtos_atomic_u32_t param_change_count;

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

/**
 * Checks a name: 1 to PARAM_NAME_MAX bytes of printable ASCII, as NFCP PARAM carries it
 */
static bool param_name_valid(
    const char *name)
{
    int len;

    for (len = 0; name[len] != '\0'; len++) {
        if ((uint8_t) name[len] < 0x21 || (uint8_t) name[len] > 0x7e || len >= PARAM_NAME_MAX) {
            return false;
        }
    }
    return len > 0;
}

void param_init(
    void)
{
    /* All of the state: the unit test loads several sets */
    param_table = map_create();
    param_count = 0;
    param_order = NULL;
    param_sorted = NULL;
}

int param_define(
    int argc,
    char *const *argv)
{
    param_num_t def;
    param_value_t *const dest[] = {&def.head.value, &def.min, &def.max};
    param_t *param;
    lk_type_t type;
    int i;

    if (argc < 3) {
        cf_error("Args %d, need %d", argc, 3);
        return -1;
    }
    /* The types up to int: no parameter is a permit to arm */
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
    if (!param_name_valid(argv[0])) {
        cf_error("Bad var name");
        return -1;
    }
    if (map_get(param_table, argv[0]) != NULL) {
        cf_error("Dup var %s", argv[0]);
        return -1;
    }
    if (param_count == UINT16_MAX) {
        cf_error("Vars >%u", (unsigned int) UINT16_MAX);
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
    param_count++;
    return 0;
}

void param_fix(
    void)
{
    param_entry_t *order;
    uint16_t *sorted;
    map_iter_t iter;
    const char *name;
    void *param;
    uint16_t i;
    uint16_t j;

    if (param_order != NULL) {
        return;
    }
    order = rtos_malloc(sizeof(param_entry_t) * param_count);
    sorted = rtos_malloc(sizeof(uint16_t) * param_count);

    /* The map keeps the order of insertion, and a name is never inserted twice */
    map_iter_start(&iter, param_table);
    for (i = 0; map_iter_next(&iter, &name, &param); i++) {
        order[i].name = name;
        order[i].param = param;
        /* Insertion sort: few parameters, sorted once */
        for (j = i; j > 0 && strops_cmp(order[sorted[j - 1]].name, name) > 0; j--) {
            sorted[j] = sorted[j - 1];
        }
        sorted[j] = i;
    }
    param_sorted = sorted;
    param_order = order;
}

uint16_t param_get_count(
    void)
{
    return param_count;
}

param_t *param_get_by_index(
    uint16_t index)
{
    return (index < param_count) ? param_order[index].param : NULL;
}

const char *param_get_name(
    uint16_t index)
{
    return (index < param_count) ? param_order[index].name : NULL;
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

param_value_t param_get_value(
    const param_t *param)
{
    return param->value;
}

void param_get_range(
    const param_t *param,
    param_value_t *min,
    param_value_t *max)
{
    const param_num_t *num = (const param_num_t *) param;

    /* A bool has no stored range */
    if (param->type == LK_TYPE_BOOL) {
        min->b = false;
        max->b = true;
    } else {
        *min = num->min;
        *max = num->max;
    }
}

uint32_t param_value_to_word(
    lk_type_t type,
    param_value_t value)
{
    uint32_t word;

    /* Only the bool member is set: the other bytes of the union are undefined */
    if (type == LK_TYPE_BOOL) {
        return value.b ? 1 : 0;
    }
    /* A float and an int32_t share the 32 bits of the union */
    memcpy(&word, &value, sizeof(word));
    return word;
}

void param_get_digest(
    uint8_t digest[SHA256_SIZE])
{
    sha256_t ctx;
    /* 0x00, the type, the value */
    uint8_t tail[6];
    const param_entry_t *entry;
    uint32_t word;
    uint16_t i;

    sha256_init(&ctx);
    for (i = 0; i < param_count; i++) {
        entry = &param_order[param_sorted[i]];
        word = param_value_to_word(entry->param->type, entry->param->value);
        tail[0] = 0x00;
        tail[1] = (uint8_t) entry->param->type;
        tail[2] = (uint8_t) (word >> 24);
        tail[3] = (uint8_t) (word >> 16);
        tail[4] = (uint8_t) (word >> 8);
        tail[5] = (uint8_t) word;
        sha256_update(&ctx, entry->name, (uint32_t) strlen(entry->name));
        sha256_update(&ctx, tail, sizeof(tail));
    }
    sha256_final(&ctx, digest);
}

void *param_get_value_ptr(
    param_t *param)
{
    /* Points to every member of the union */
    return &param->value;
}

int param_set_value(
    param_t *param,
    lk_type_t type,
    param_value_t value)
{
    if (param->type != type || !param_in_range(param, value)) {
        return -1;
    }
    param->value = value;
    /* Several nfcp instances write from separate tasks: a plain increment loses a count when two writes interleave. */
    rtos_atomic_u32_add(&param_change_count, 1);
    return 0;
}

uint32_t param_get_change_count(
    void)
{
    return rtos_atomic_u32_load(&param_change_count);
}
