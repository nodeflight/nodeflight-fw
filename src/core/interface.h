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

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct if_rs_s if_rs_t;
typedef struct if_header_s if_header_t;

/**
 * An interface as a module holds it, see integration/kernel_object.h; index 0 is none
 *
 * IF_GPIO(), IF_SERIAL(), IF_PWM() and IF_SPI() give the handle of the type (core/interface_types.h).
 */
typedef struct if_handle_s {
    uint16_t index;
} if_handle_t;

#include "core/peripheral.h"
#include "core/resource.h"

/* A resource that an interface claimed: the option of its slot that the `per` line chose */
struct if_rs_s {
    const pp_inst_rs_t *opt;
};

/**
 * Interface header
 *
 * Each inteface has its storage. All interfaces has in common that the first argument
 * is this header, which means all interface pointers can be type cast to the header to
 * determine its type.
 */
struct if_header_s {
    const pp_inst_decl_t *peripheral;
    if_rs_t *rscs;           /* resources in use */
    const if_header_t *next; /* the interface created before this one */
};

/**
 * Creates the interface of a peripheral instance and claims its resources
 *
 * An instance has one interface at most: two would set up the same hardware twice.
 *
 * @param argv the peripheral instance, then one resource per slot
 * @param type expected peripheral type, or PP_NONE for any
 * @return the interface, or NULL after reporting the reason with cf_error()
 */
if_header_t *if_create(
    int argc,
    char *const *argv,
    pp_type_t type);

/**
 * Gives an interface of the type its handle, for modules of the stage that loads
 *
 * @return 0, or -1 after reporting the reason with cf_error()
 */
__attribute__((warn_unused_result)) int if_register(
    if_header_t *iface,
    pp_type_t type,
    if_handle_t *handle);

/**
 * Logs a line for each serial port that has lost received bytes, with their number
 */
void if_log_rx_lost(void);

/**
 * Returns true for pin_none and dma_none: the slot uses no resource
 */
bool if_rs_is_none(const if_rs_t *rs);

/**
 * Gets the unit and member of the resource of a slot, as rs_get_place()
 *
 * @return false for pin_none and dma_none
 */
bool if_rs_get_place(
    const if_rs_t *rs,
    uint8_t *unit,
    uint16_t *member);
