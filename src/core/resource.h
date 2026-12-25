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
#include <stdbool.h>

/* rs_get_count_avail() of a resource that any number of slots take: pin_none, dma_none */
#define RS_COUNT_INF 0xffff

/* rs_id_t.num of pin_none and dma_none */
#define RS_NUM_NONE  0xffff

/* Bytes of the name of a resource, with its terminating zero */
#define RS_NAME_LEN  16

/* The kinds of resources, rs_id_t.kind, as the CAP class reports them: the kinds pin and dma of the hardware
 * descriptions (docs/hardware_descriptions.md) */
#define RS_TYPE_PIN  1
#define RS_TYPE_DMA  2

typedef struct rs_id_s rs_id_t;
typedef struct rs_unit_decl_s rs_unit_decl_t;
typedef struct rs_kind_decl_s rs_kind_decl_t;

/**
 * Resource of the chip, passed by value. num identifies the resource in its kind: the num_base of its unit plus its
 * member; RS_NUM_NONE for pin_none and dma_none. A driver takes the unit and member from rs_get_place() and does not
 * decode num.
 */
struct rs_id_s {
    uint16_t num;
    uint8_t kind;
};

/**
 * Unit of a kind on the chip, a port of pins or a DMA controller, generated from the hardware description of its
 * family into resource_index.c. Its members have the numbers num_base to num_base + members - 1. index is the position
 * of the unit in the family, the port or controller of the driver (port a 0, DMA controller 1 0); name its character
 * in the names of the resources, 0 for the single unit of a kind whose names have none.
 */
struct rs_unit_decl_s {
    uint16_t num_base;
    uint16_t members;
    uint8_t index;
    char name;
};

/**
 * Kind of resource on the chip, generated from the hardware description of its family into resource_index.c
 *
 * The name of a resource is the prefix, '_', the name of its unit unless 0, member_sep unless 0, and the member in
 * decimal, in at least member_digits digits: pin_a07, dma_2_4, pin_29. The name of RS_NUM_NONE is the prefix and
 * "_none". units lists the units of the kind on the chip, in the order of the family.
 */
struct rs_kind_decl_s {
    char prefix[4];
    uint8_t kind;
    uint8_t member_sep;
    uint8_t member_digits;
    uint8_t unit_count;
    const rs_unit_decl_t *units;
    /* The bit of num 0 in the claims of rs_allocate(); each kind has a bit for every number of the units of the
     * family */
    uint16_t bit_base;
};

/**
 * Returns the number of resources of the chip
 */
int rs_get_count(
    void);

/**
 * Finds the resource at a position in the numbering of the CAP class: the kinds in the order of their prefixes, and
 * within a kind the members of its units on the chip in the order of the family, then RS_NUM_NONE. The order is that
 * of the names, which hwdesc.py checks for every chip.
 *
 * @return false for a position beyond the last resource
 */
bool rs_get_by_index(
    int index,
    rs_id_t *id);

/**
 * Gets the unit of a resource, its position in the family, and its member in the unit: port and pin of a pin,
 * controller and stream of a DMA stream
 *
 * @return false for pin_none and dma_none, which have neither
 */
bool rs_get_place(
    rs_id_t id,
    uint8_t *unit,
    uint16_t *member);

/**
 * Writes the name of a resource, terminated: pin_a07, dma_2_4, pin_none
 */
void rs_get_name(
    rs_id_t id,
    char name[RS_NAME_LEN]);

/**
 * Returns the number of slots that can hold a resource at once: 1, or RS_COUNT_INF for RS_NUM_NONE
 */
uint16_t rs_get_count_avail(
    rs_id_t id);

/**
 * Claims a resource; RS_NUM_NONE takes any number of claims
 *
 * @return false if the resource is claimed already
 */
bool rs_allocate(
    rs_id_t id);

/**
 * Gives back a resource claimed by rs_allocate(), so another interface can claim it
 */
void rs_release(
    rs_id_t id);
