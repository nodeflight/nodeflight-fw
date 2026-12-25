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

#include "core/interface.h"
#include "core/config.h"
#include "lib/strops.h"
#include "integration/rtos.h"

/* The heap never frees, so only the claims are given back */
static void if_rs_release(
    const if_rs_t *rscs,
    int count)
{
    int i;
    for (i = 0; i < count; i++) {
        rs_release(rscs[i].decl);
    }
}

static if_rs_t *if_rs_allocate(
    const pp_inst_decl_t *peripheral,
    int argc,
    char *const *argv)
{
    int rsc_count = peripheral->decl->num_rscs;
    int i;

    /* cf_init() rejects a per line of another count */
    if (rsc_count != argc) {
        return NULL;
    }

    if_rs_t *rscs = rtos_malloc(sizeof(if_rs_t) * rsc_count);

    /* Fetch resources */
    for (i = 0; i < rsc_count; i++) {
        if_rs_t *rsc = &rscs[i];
        rsc->decl = rs_get_by_tag(argv[i]);
        rsc->opt = pp_get_rs_by_tag(peripheral, i, argv[i]);
        if (rsc->decl == NULL || rsc->opt == NULL) {
            cf_error("Bad resource %s", argv[i]);
            return NULL;
        }
    }

    /* Allocate resources */
    for (i = 0; i < rsc_count; i++) {
        if_rs_t *rsc = &rscs[i];
        if (!rs_allocate(rsc->decl)) {
            if_rs_release(rscs, i);
            cf_error("Resource busy %s", argv[i]);
            return NULL;
        }
    }

    return rscs;
}

bool if_rs_is_none(
    const if_rs_t *rs)
{
    return rs->decl->num == RS_NUM_NONE;
}

bool if_rs_get_place(
    const if_rs_t *rs,
    uint8_t *unit,
    uint16_t *member)
{
    return rs_get_place(rs->decl, unit, member);
}

if_header_t *if_create(
    int argc,
    char *const *argv,
    pp_type_t type)
{
    if (argc < 1) {
        return NULL;
    }
    const pp_inst_decl_t *decl = pp_get_by_tag(argv[0]);
    if (decl == NULL) {
        cf_error("Unknown peripheral %s", argv[0]);
        return NULL;
    }
    if (type != PP_NONE && type != decl->decl->type) {
        cf_error("Bad type %s", argv[0]);
        return NULL;
    }

    if_header_t *iface = rtos_malloc(decl->decl->storage_size);
    iface->peripheral = decl;
    iface->rscs = if_rs_allocate(decl, argc - 1, &argv[1]);
    if (iface->rscs == NULL) {
        return NULL;
    }
    if (decl->decl->init(iface) < 0) {
        if_rs_release(iface->rscs, decl->decl->num_rscs);
        cf_error("Cannot init %s", argv[0]);
        return NULL;
    }

    return iface;
}
