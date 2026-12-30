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
#include "lib/strops.h"

#include <math.h>
#include <string.h>

typedef struct param_num_s param_num_t;

/* A bool parameter is only this part. The name follows the parameter in its block */
struct param_s {
    /* In the order of the `var` lines */
    param_t *next;
    /* In the order of the names */
    param_t *next_by_name;
    const char *name;
    lk_type_t type;
    /* In the memory of the stage, since links read it. The rest is kernel memory */
    param_value_t *value;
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

static param_t *param_first;
static param_t **param_tail;
static param_t *param_first_by_name;
static uint16_t param_count;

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
    param_first = NULL;
    param_tail = &param_first;
    param_first_by_name = NULL;
    param_count = 0;
}

int param_define(
    int argc,
    char *const *argv)
{
    param_num_t def = {0};
    param_value_t value;
    param_value_t *const dest[] = {&value, &def.min, &def.max};
    param_t *param;
    param_t **by_name;
    char *name;
    lk_type_t type;
    size_t size;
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
    if (param_get(argv[0]) != NULL) {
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
    if (!param_in_range(&def.head, value)) {
        cf_error("Range %s", argv[2]);
        return -1;
    }

    /* Allocated only for an accepted line: the heap never frees */
    size = (type == LK_TYPE_BOOL) ? sizeof(param_t) : sizeof(param_num_t);
    if (rtos_alloc_stage((void **) &def.head.value, sizeof(*def.head.value)) < 0 ||
        rtos_alloc((void **) &param, size + strlen(argv[0]) + 1) < 0) {
        return -1;
    }
    *def.head.value = value;
    memcpy(param, &def, size);
    name = (char *) param + size;
    strcpy(name, argv[0]);
    param->name = name;

    for (by_name = &param_first_by_name; *by_name != NULL; by_name = &(*by_name)->next_by_name) {
        if (strops_cmp((*by_name)->name, name) > 0) {
            break;
        }
    }
    param->next_by_name = *by_name;
    *by_name = param;
    *param_tail = param;
    param_tail = &param->next;
    param_count++;
    return 0;
}

uint16_t param_get_count(
    void)
{
    return param_count;
}

param_t *param_get_by_index(
    uint16_t index)
{
    param_t *param;

    for (param = param_first; param != NULL && index > 0; param = param->next) {
        index--;
    }
    return param;
}

const char *param_get_name(
    const param_t *param)
{
    return param->name;
}

param_t *param_get(
    const char *name)
{
    param_t *param;

    for (param = param_first; param != NULL; param = param->next) {
        if (strops_cmp(param->name, name) == 0) {
            return param;
        }
    }
    return NULL;
}

lk_type_t param_get_type(
    const param_t *param)
{
    return param->type;
}

param_value_t param_get_value(
    const param_t *param)
{
    return *param->value;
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
    const param_t *param;
    uint32_t word;

    sha256_init(&ctx);
    for (param = param_first_by_name; param != NULL; param = param->next_by_name) {
        word = param_value_to_word(param->type, *param->value);
        tail[0] = 0x00;
        tail[1] = (uint8_t) param->type;
        tail[2] = (uint8_t) (word >> 24);
        tail[3] = (uint8_t) (word >> 16);
        tail[4] = (uint8_t) (word >> 8);
        tail[5] = (uint8_t) word;
        sha256_update(&ctx, param->name, (uint32_t) strlen(param->name));
        sha256_update(&ctx, tail, sizeof(tail));
    }
    sha256_final(&ctx, digest);
}

void *param_get_value_ptr(
    param_t *param)
{
    /* Points to every member of the union */
    return param->value;
}

int param_set_value(
    param_t *param,
    lk_type_t type,
    param_value_t value)
{
    if (param->type != type || !param_in_range(param, value)) {
        return -1;
    }
    *param->value = value;
    /* Several nfcp instances write from separate tasks: a plain increment loses a count when two writes interleave. */
    rtos_atomic_u32_add(&param_change_count, 1);
    return 0;
}

uint32_t param_get_change_count(
    void)
{
    return rtos_atomic_u32_load(&param_change_count);
}
