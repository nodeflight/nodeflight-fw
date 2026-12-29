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

#include "lib/map.h"
#include "lib/strops.h"
#include "integration/rtos.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

void map_init(
    map_t *map)
{
    memset(map, 0, sizeof(*map));
}

int map_set(
    map_t *map,
    const char *tag,
    void *new_value)
{
    int i;
    while (map != NULL) {
        for (i = 0; i < MAP_ELEMS_PER_CHUNK; i++) {
            if (map->elems[i].tag == NULL) {
                /* New element */
                /* Another task can look up an element meanwhile, and finds it by the tag */
                map->elems[i].ptr = new_value;
                rtos_compiler_barrier();
                map->elems[i].tag = tag;
                return 0;
            } else if (0 == strops_cmp(map->elems[i].tag, tag)) {
                /* Replace old */
                map->elems[i].ptr = new_value;
                return 0;
            }
        }
        if (map->next == NULL) {
            /* At end of chain, need more space */
            if (rtos_alloc((void **) &map->next, sizeof(map_t)) < 0) {
                return -1;
            }
        }
        map = map->next;
    }
    return -1;
}

void *map_get(
    const map_t *map,
    const char *tag)
{
    int i;
    while (map != NULL) {
        for (i = 0; i < MAP_ELEMS_PER_CHUNK; i++) {
            if (map->elems[i].tag == NULL) {
                /* End of list */
                return NULL;
            } else if (0 == strops_cmp(map->elems[i].tag, tag)) {
                /* Correct value */
                return map->elems[i].ptr;
            }
        }
        map = map->next;
    }
    return NULL;
}

void map_iter_start(
    map_iter_t *iter,
    const map_t *map)
{
    iter->map = map;
    iter->next_index = 0;
}

bool map_iter_next(
    map_iter_t *iter,
    const char **name,
    void **value)
{
    if (iter->map == NULL) {
        /* No more pages available, end of iteration */
        return false;
    }
    if (iter->map->elems[iter->next_index].tag == NULL) {
        /* End of iteration */
        return false;
    }

    /* Store values */
    *name = iter->map->elems[iter->next_index].tag;
    *value = iter->map->elems[iter->next_index].ptr;

    /* Step forward */
    iter->next_index++;
    if (iter->next_index >= MAP_ELEMS_PER_CHUNK) {
        /* Next chunk */
        iter->next_index = 0;
        iter->map = iter->map->next;
    }
    return true;
}
