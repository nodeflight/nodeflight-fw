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

#include <stdint.h>

#include "core/resource.h"

/**********************
 * Common
 **********************/
typedef struct pp_decl_s pp_decl_t;
typedef struct pp_inst_decl_s pp_inst_decl_t;
typedef struct pp_inst_rs_s pp_inst_rs_t;

/**
 * Peripheral type
 *
 * The type models the method of access, not the external behaviour. If it modelled as a
 * serial port which handles stream-based IO, it is a serial port independent of being an UART
 * or TCP. Is is a value_out port independent of being a DSHOT, PWM or DAC output.
 */

typedef enum pp_type_s {
    PP_NONE = 0,
    PP_GPIO,
    PP_SERIAL,
    PP_PWM,
    PP_SPI
} pp_type_t;

#include "core/interface.h"

/**
 * Initializes an interface of a peripheral type, from a `per` line
 *
 * The init function of each peripheral type is found by name: `<file>_<type>_init`, or `<file>_init` for the type
 * named as its file. `<file>_md.h`, generated from `<file>.kdl`, declares it with this type, so the compiler checks
 * its signature.
 *
 * @param iface the interface, storage_size bytes; its resources (rscs) are claimed, in the order of the description.
 *              Index them with the `<FILE>_..._ARG_<NAME>` constants of `<file>_md.h`.
 * @return 0, or a negative value on failure
 */
typedef int pp_init_t(
    if_header_t *iface);

/**
 * Declaration of a peripheral type, generated from its description `<file>.kdl` into `<file>_md.c`
 * (docs/peripheral_descriptions.md)
 */
struct pp_decl_s {
    const char *name;
    pp_type_t type;
    uint16_t num_rscs;
    pp_init_t *init;
    int storage_size;
};

/**
 * Peripheral instance of the chip, generated from the hardware description of its family into peripheral_index.c
 * (docs/hardware_descriptions.md)
 */
struct pp_inst_decl_s {
    const pp_decl_t *decl;
    const char *tag;
    /* The resources each argument accepts, num_rscs_opts entries; NULL for a type without arguments */
    const pp_inst_rs_t *rscs;
    /* The constant definition of the instance for its driver (`<TYPE>_DEF`), or NULL */
    void *storage;
    uint8_t num_rscs_opts;
};

/**
 * Resource that an argument of an instance accepts, with the attribute that the driver reads: the alternate function
 * of a pin, 0x0100 for the complementary output of a timer channel, the channel of a DMA stream. num and kind are the
 * rs_id_t of the resource, held apart so the option takes 6 B, not 8; pp_get_rs_id() joins them.
 */
struct pp_inst_rs_s {
    uint16_t attr;
    uint16_t num;
    uint8_t kind;
    uint8_t arg_nr;
};

/**
 * Returns the resource of an option, for the rs_* calls
 */
static inline rs_id_t pp_get_rs_id(
    const pp_inst_rs_t *rsc)
{
    return (rs_id_t) { .num = rsc->num, .kind = rsc->kind };
}

const pp_inst_decl_t *pp_get_by_index(
    int index);

const int pp_get_count(
    void);

const pp_inst_decl_t *pp_get_by_tag(
    const char *tag);

/**
 * Finds the option of an argument of an instance by the name of its resource
 *
 * @return the option, or NULL if the argument accepts no resource of the name
 */
const pp_inst_rs_t *pp_get_rs_by_tag(
    const pp_inst_decl_t *peripheral,
    int arg_nr,
    const char *tag);
