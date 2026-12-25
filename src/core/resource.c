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

#include "core/resource.h"

#include "resource_index.h"

#include <stddef.h>

/* The claims, one bit per resource at bit_base + num of its kind. One byte above the bits at a multiple of 8, as ISO C
 * has no empty arrays. */
static uint8_t rs_allocated[RESOURCE_INDEX_BITS / 8 + 1];

static const rs_kind_decl_t *rs_get_kind(
    uint8_t kind)
{
    int k;
    for (k = 0; k < resource_index_kind_count; k++) {
        if (resource_index_kinds[k].kind == kind) {
            return &resource_index_kinds[k];
        }
    }
    return NULL;
}

/* Returns the unit of the chip that holds number num of a kind, or NULL for RS_NUM_NONE, which no unit holds, and for a
 * kind not on the chip */
static const rs_unit_decl_t *rs_get_unit(
    const rs_kind_decl_t *kind,
    uint16_t num)
{
    int u;
    if (kind == NULL) {
        return NULL;
    }
    for (u = 0; u < kind->unit_count; u++) {
        const rs_unit_decl_t *unit = &kind->units[u];
        if (num >= unit->num_base && num - unit->num_base < unit->members) {
            return unit;
        }
    }
    return NULL;
}

/* Returns the byte of rs_allocated that holds the claim of a resource and sets mask to its bit, or returns NULL for
 * RS_NUM_NONE, which has no claims, and for a kind not on the chip */
static uint8_t *rs_get_claim(
    rs_id_t id,
    uint8_t *mask)
{
    const rs_kind_decl_t *kind = rs_get_kind(id.kind);
    if (kind == NULL || id.num == RS_NUM_NONE) {
        return NULL;
    }
    uint32_t bit = kind->bit_base + id.num;
    *mask = 1 << (bit % 8);
    return &rs_allocated[bit / 8];
}

int rs_get_count(
    void)
{
    int count = 0;
    int k;
    int u;
    for (k = 0; k < resource_index_kind_count; k++) {
        const rs_kind_decl_t *kind = &resource_index_kinds[k];
        /* RS_NUM_NONE */
        count++;
        for (u = 0; u < kind->unit_count; u++) {
            count += kind->units[u].members;
        }
    }
    return count;
}

bool rs_get_by_index(
    int index,
    rs_id_t *id)
{
    int k;
    int u;
    if (index < 0) {
        return false;
    }
    for (k = 0; k < resource_index_kind_count; k++) {
        const rs_kind_decl_t *kind = &resource_index_kinds[k];
        id->kind = kind->kind;
        for (u = 0; u < kind->unit_count; u++) {
            const rs_unit_decl_t *unit = &kind->units[u];
            if (index < unit->members) {
                id->num = unit->num_base + index;
                return true;
            }
            index -= unit->members;
        }
        if (index == 0) {
            id->num = RS_NUM_NONE;
            return true;
        }
        index--;
    }
    return false;
}

bool rs_get_place(
    rs_id_t id,
    uint8_t *unit,
    uint16_t *member)
{
    const rs_unit_decl_t *decl = rs_get_unit(rs_get_kind(id.kind), id.num);
    if (decl == NULL) {
        return false;
    }
    *unit = decl->index;
    *member = id.num - decl->num_base;
    return true;
}

void rs_get_name(
    rs_id_t id,
    char name[RS_NAME_LEN])
{
    static const char none[] = "none";
    const rs_kind_decl_t *kind = rs_get_kind(id.kind);
    const rs_unit_decl_t *unit = rs_get_unit(kind, id.num);
    char *ptr = name;
    int i;
    /* A number that no unit of the chip holds has an empty name, which matches no tag */
    if (kind != NULL && (unit != NULL || id.num == RS_NUM_NONE)) {
        for (i = 0; kind->prefix[i] != '\0'; i++) {
            *(ptr++) = kind->prefix[i];
        }
        *(ptr++) = '_';
        if (unit == NULL) {
            for (i = 0; none[i] != '\0'; i++) {
                *(ptr++) = none[i];
            }
        } else {
            uint16_t member = id.num - unit->num_base;
            uint16_t rest = member;
            int digits = 1;
            if (unit->name != 0) {
                *(ptr++) = unit->name;
            }
            if (kind->member_sep != 0) {
                *(ptr++) = kind->member_sep;
            }
            while (rest >= 10) {
                rest /= 10;
                digits++;
            }
            if (digits < kind->member_digits) {
                digits = kind->member_digits;
            }
            /* hwdesc.py checks that every name fits RS_NAME_LEN */
            ptr += digits;
            for (i = 1; i <= digits; i++) {
                ptr[-i] = '0' + member % 10;
                member /= 10;
            }
        }
    }
    *ptr = '\0';
}

uint16_t rs_get_count_avail(
    rs_id_t id)
{
    return id.num == RS_NUM_NONE ? RS_COUNT_INF : 1;
}

bool rs_allocate(
    rs_id_t id)
{
    uint8_t mask;
    uint8_t *claim = rs_get_claim(id, &mask);
    if (claim == NULL) {
        return id.num == RS_NUM_NONE;
    }
    if (*claim & mask) {
        return false;
    }
    *claim |= mask;
    return true;
}

void rs_release(
    rs_id_t id)
{
    uint8_t mask;
    uint8_t *claim = rs_get_claim(id, &mask);
    if (claim != NULL) {
        *claim &= ~mask;
    }
}
