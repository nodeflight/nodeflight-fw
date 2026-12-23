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

/* The kinds of resources, rs_decl_t.type, as the CAP class reports them: the kinds pin and dma of the hardware
 * descriptions (docs/hardware_descriptions.md) */
#define RS_TYPE_PIN  1
#define RS_TYPE_DMA  2

typedef struct rs_decl_s rs_decl_t;
typedef struct rs_state_s rs_state_t;

/**
 * Resource of the chip, generated from the hardware description of its family into resource_index.c. ref
 * identifies the resource for its driver: GPIO_ID or DMA_ID of src/platform/stm32/resource/
 */
struct rs_decl_s {
    char name[16];
    uint16_t type;
    uint16_t count_avail;
    uint32_t ref;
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

bool rs_allocate(
    const rs_decl_t *rsc);

/**
 * Gives back a resource claimed by rs_allocate(), so another interface can claim it
 */
void rs_release(
    const rs_decl_t *rsc);
