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

#include "core/interface_types.h"
#include "core/spi_select.h"
#include "platform/rp2350/peripheral/spi_md.h"
#include "platform/rp2350/resource/dma.h"

#include "RP2350.h"
#include "hardware/regs/resets.h"
#include "hardware/structs/spi.h"

#include "integration/rtos.h"

typedef struct spi_def_s spi_def_t;
typedef struct spi_if_s spi_if_t;

struct spi_def_s {
    spi_hw_t *reg;
    uint32_t reset_bits;
    int16_t IRQn;
    uint8_t id;
};

#define SPI_DEF(_ID)                                                                                              \
    (void *) &(const spi_def_t)                                                                                   \
    {                                                                                                             \
        .reg = spi##_ID##_hw, .reset_bits = RESETS_RESET_SPI##_ID##_BITS, .IRQn = SPI##_ID##_IRQ_IRQn, .id = _ID, \
    }

/* Defined here, not in spi.c: the generated spi_md.c takes its size */
struct spi_if_s {
    if_spi_t header;
    spi_select_t select;
    spi_def_t def;

    /* The task in a transfer; NULL once the transfer has ended */
    rtos_task_t *volatile current_task;

    /* Transfer mode, selected with header.transfer */
    union {
        /* DMA mode: the RX channel ends the transfer, it takes the last byte */
        struct {
            dma_channel_t rx;
            dma_channel_t tx;
            /* Set by the interrupt handler before it clears current_task */
            volatile bool failed;
            /* Source of a transfer with no tx buffer, 0xff; and sink of one with no rx buffer */
            uint8_t tx_dummy;
            uint8_t rx_dummy;
        } dma;
        /* IRQ mode: the interrupt handler moves each byte. rx_left - tx_left bytes are in the SPI */
        struct {
            const uint8_t *tx_ptr;
            int tx_left;

            uint8_t *rx_ptr;
            int rx_left;
        } irq;
    } mode;
};
