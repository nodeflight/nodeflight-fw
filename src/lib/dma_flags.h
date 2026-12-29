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

/*
 * The flags of the DMA streams of the STM32F4 and F7: four streams share each status register, LISR or HISR. Without
 * the register definitions of the chips, so that the tests run on the host.
 */

/* FEIF, DMEIF, TEIF, HTIF and TCIF of stream 0 or 4; bit 1 is reserved (RM0431 rev 5, 8.5.1, page 245) */
#define DMA_FLAGS_STREAM 0x3dUL

/**
 * Returns the flags of one stream, at the positions of stream 0
 *
 * An interrupt handler clears what it takes here and nothing else: the end of a transfer of another stream, cleared
 * before its own handler reads it, is lost, and a task that waits for it never wakes up.
 *
 * @param status LISR or HISR
 * @param flag_bit position of the first flag of the stream in the register
 */
static inline uint32_t dma_flags_get(
    uint32_t status,
    uint8_t flag_bit)
{
    return (status >> flag_bit) & DMA_FLAGS_STREAM;
}
