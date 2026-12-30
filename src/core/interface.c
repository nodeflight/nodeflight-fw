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
#include "core/interface_types.h"
#include "core/log.h"
#include "lib/strops.h"
#include "integration/kernel_object.h"
#include "integration/rtos.h"

/* The interfaces created so far, the last one first */
static const if_header_t *if_created;

static bool if_is_created(
    const pp_inst_decl_t *peripheral)
{
    const if_header_t *iface;

    for (iface = if_created; iface != NULL; iface = iface->next) {
        if (iface->peripheral == peripheral) {
            return true;
        }
    }
    return false;
}

/* The heap never frees, so only the claims are given back */
static void if_rs_release(
    const if_rs_t *rscs,
    int count)
{
    int i;
    for (i = 0; i < count; i++) {
        rs_release(pp_get_rs_id(rscs[i].opt));
    }
}

/**
 * Claims the resources that argv names, one for each entry of rscs
 *
 * @return 0, or -1 after reporting the error, with none of them claimed
 */
static int if_rs_allocate(
    if_rs_t *rscs,
    const pp_inst_decl_t *peripheral,
    char *const *argv)
{
    int rsc_count = peripheral->decl->num_rscs;
    int i;

    /* Fetch resources */
    for (i = 0; i < rsc_count; i++) {
        if_rs_t *rsc = &rscs[i];
        rsc->opt = pp_get_rs_by_tag(peripheral, i, argv[i]);
        if (rsc->opt == NULL) {
            cf_error("Bad resource %s", argv[i]);
            return -1;
        }
    }

    /* Allocate resources */
    for (i = 0; i < rsc_count; i++) {
        if_rs_t *rsc = &rscs[i];
        if (!rs_allocate(pp_get_rs_id(rsc->opt))) {
            if_rs_release(rscs, i);
            cf_error("Resource busy %s", argv[i]);
            return -1;
        }
    }

    return 0;
}

bool if_rs_is_none(
    const if_rs_t *rs)
{
    return rs->opt->num == RS_NUM_NONE;
}

bool if_rs_get_place(
    const if_rs_t *rs,
    uint8_t *unit,
    uint16_t *member)
{
    return rs_get_place(pp_get_rs_id(rs->opt), unit, member);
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
    if (if_is_created(decl)) {
        cf_error("Peripheral busy %s", argv[0]);
        return NULL;
    }

    /* cf_init() rejects a per line of another count */
    if (argc - 1 != decl->decl->num_rscs) {
        return NULL;
    }

    /* The resources are behind the storage of the interface, whose size is a multiple of the alignment of a pointer */
    if_header_t *iface;
    if (rtos_alloc((void **) &iface, decl->decl->storage_size + sizeof(if_rs_t) * decl->decl->num_rscs) < 0) {
        return NULL;
    }
    iface->peripheral = decl;
    iface->rscs = (if_rs_t *) ((uint8_t *) iface + decl->decl->storage_size);
    if (if_rs_allocate(iface->rscs, decl, &argv[1]) < 0) {
        return NULL;
    }
    if (decl->decl->init(iface) < 0) {
        if_rs_release(iface->rscs, decl->decl->num_rscs);
        cf_error("Cannot init %s", argv[0]);
        return NULL;
    }
    iface->next = if_created;
    if_created = iface;

    return iface;
}

int if_register(
    if_header_t *iface,
    pp_type_t type,
    if_handle_t *handle)
{
    static const kernel_object_kind_t kinds[] = {
        [PP_GPIO] = KERNEL_OBJECT_GPIO,
        [PP_SERIAL] = KERNEL_OBJECT_SERIAL,
        [PP_PWM] = KERNEL_OBJECT_PWM,
        [PP_SPI] = KERNEL_OBJECT_SPI,
    };

    return kernel_object_register(kinds[type], iface, &handle->index);
}

void if_log_rx_lost(
    void)
{
    const if_header_t *iface;
    const if_serial_t *serial;
    uint32_t lost;

    for (iface = if_created; iface != NULL; iface = iface->next) {
        if (iface->peripheral->decl->type != PP_SERIAL) {
            continue;
        }
        serial = (const if_serial_t *) iface;
        lost = serial->get_rx_lost != NULL ? serial->get_rx_lost(serial) : 0;
        if (lost > 0) {
            log_synced_println("[serial warning]: Lost bytes on %s: %lu", iface->peripheral->tag, (unsigned long) lost);
        }
    }
}
