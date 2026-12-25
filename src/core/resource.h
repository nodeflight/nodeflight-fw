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

/* count_avail of a resource that any number of slots take: pin_none, dma_none */
#define RS_COUNT_INF 0xffff

/* rs_decl_t.num of pin_none and dma_none */
#define RS_NUM_NONE  0xffff

/* The kinds of resources, rs_decl_t.type, as the CAP class reports them: the kinds pin and dma of the hardware
 * descriptions (docs/hardware_descriptions.md) */
#define RS_TYPE_PIN  1
#define RS_TYPE_DMA  2

typedef struct rs_decl_s rs_decl_t;
typedef struct rs_state_s rs_state_t;

/**
 * Resource of the chip, generated from the hardware description of its family into resource_index.c. num identifies
 * the resource in its kind: the members of the units before its unit in the family, plus its member. unit is the
 * position of its unit in the family (port a 0, DMA controller 1 0), member its position in the unit. pin_none and
 * dma_none have num RS_NUM_NONE and no unit or member.
 */
struct rs_decl_s {
    char name[16];
    uint16_t type;
    uint16_t count_avail;
    uint16_t num;
    uint16_t member;
    uint8_t unit;
};

/* Running state of the rs */
struct rs_state_s {
    uint8_t count_allocated;
};

rs_state_t *rs_get_state(
    const rs_decl_t *rsc);

const rs_decl_t *rs_get_by_id(
    int index);

int rs_get_count(
    void);

const rs_decl_t *rs_get_by_tag(
    const char *tag);

/**
 * Gets the unit of a resource, its position in the family, and its member in the unit: port and pin of a pin,
 * controller and stream of a DMA stream
 *
 * @return false for pin_none and dma_none, which have neither
 */
bool rs_get_place(
    const rs_decl_t *rsc,
    uint8_t *unit,
    uint16_t *member);

bool rs_allocate(
    const rs_decl_t *rsc);

/**
 * Gives back a resource claimed by rs_allocate(), so another interface can claim it
 */
void rs_release(
    const rs_decl_t *rsc);
