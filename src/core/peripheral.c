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

#include "core/peripheral.h"
#include "core/resource.h"
#include "lib/strops.h"

#include "peripheral_index.h"

#include <stddef.h>

const pp_inst_decl_t *pp_get_by_index(
    int index)
{
    if (index < 0 || index >= peripheral_index_count) {
        return NULL;
    }
    return &peripheral_index[index];
}

const int pp_get_count(
    void)
{
    return peripheral_index_count;
}

const pp_inst_decl_t *pp_get_by_tag(
    const char *tag)
{
    int i;
    for (i = 0; i < peripheral_index_count; i++) {
        if (0 == strops_cmp(peripheral_index[i].tag, tag)) {
            return &peripheral_index[i];
        }
    }
    return NULL;
}

const pp_inst_rs_t *pp_get_rs_by_tag(
    const pp_inst_decl_t *peripheral,
    int arg_nr,
    const char *tag)
{
    char name[RS_NAME_LEN];
    int i;
    for (i = 0; i < peripheral->num_rscs_opts; i++) {
        const pp_inst_rs_t *rsc = &peripheral->rscs[i];
        if (rsc->arg_nr != arg_nr) {
            continue;
        }
        /* Every option is a resource of the chip, so its name is the only check of the tag */
        rs_get_name(pp_get_rs_id(rsc), name);
        if (0 == strops_cmp(name, tag)) {
            return rsc;
        }
    }
    return NULL;
}
