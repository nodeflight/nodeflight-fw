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

/**
 * The memory of the configuration stages: what rtos_alloc_stage() returns while a stage loads
 *
 * The stages are numbered from 1 in the order of their load. Number 0 stands for the firmware itself, which has no
 * range. The memory of a stage starts at its stage_begin() and ends where that of the next stage starts, so no two
 * ranges overlap.
 */

/** The addresses from start up to, and without, end */
typedef struct stage_range_s {
    const uint8_t *start;
    const uint8_t *end;
} stage_range_t;

/**
 * Starts the memory of the next stage; only the loader calls it
 *
 * @return 0, or -1 when the entry of the stage does not fit, as rtos_alloc()
 */
__attribute__((warn_unused_result)) int stage_begin(void);

/**
 * Returns the number of stages begun, which is the number of the last one; 0 before the first
 */
uint16_t stage_get_count(void);

/**
 * Returns the memory of a stage. That of the last stage grows with each allocation
 *
 * @param number from 1 to stage_get_count()
 */
stage_range_t stage_get_range(uint16_t number);

/**
 * Returns the number of the stage whose memory holds an address, or 0 for any other memory
 */
uint16_t stage_get_by_address(const void *address);
