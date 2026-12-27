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

#include "core/interface.h"

#include "RP2350.h"
#include "hardware/structs/dma.h"
#include "hardware/structs/dma_debug.h"

/* All pages are of the RP2350 datasheet, edition 2026-11-19 */

/* Transfers of one sequence: 28 bits (page 1041) */
#define DMA_MAX_COUNT UINT32_C(0x0fffffff)

/* flags of dma_start(), bits of CTRL (pages 1041-1043) */
#define DMA_INCR_READ     DMA_CH0_CTRL_TRIG_INCR_READ_BITS
#define DMA_INCR_WRITE    DMA_CH0_CTRL_TRIG_INCR_WRITE_BITS
#define DMA_HIGH_PRIORITY DMA_CH0_CTRL_TRIG_HIGH_PRIORITY_BITS
/* The channel interrupts only at a bus error, not at the end of a sequence */
#define DMA_ERROR_IRQ_ONLY DMA_CH0_CTRL_TRIG_IRQ_QUIET_BITS

typedef struct dma_channel_s dma_channel_t;

/* The channel of a slot, and the transfer request that paces it */
struct dma_channel_s {
    uint8_t id;
    uint8_t treq;
};

/* Runs in the interrupt at the end of a sequence, and at a bus error, which halts the channel */
typedef void (*dma_callback_t)(void *storage);

/**
 * Gets the DMA channel of a slot
 *
 * @return false for dma_none
 */
bool dma_get_channel(
    const if_rs_t *rs,
    dma_channel_t *channel);

/**
 * Takes the DMA out of reset and enables the interrupt of a channel; before the first dma_start() of the channel
 */
void dma_enable_irq(
    dma_channel_t channel,
    dma_callback_t callback,
    void *storage);

/**
 * Stops two channels before the end of their sequences, and clears their errors and interrupts
 */
void dma_abort_pair(
    dma_channel_t a,
    dma_channel_t b);

/**
 * Starts a sequence of count transfers of one byte, 1 to DMA_MAX_COUNT, on a channel that is not running
 */
static inline void dma_start(
    dma_channel_t channel,
    uint32_t flags,
    uint32_t read_addr,
    uint32_t write_addr,
    uint32_t count)
{
    dma_channel_hw_t *reg = &dma_hw->ch[channel.id];

    reg->read_addr = read_addr;
    reg->write_addr = write_addr;
    reg->transfer_count = count;
    /* The write to CTRL starts the channel. A channel that chains to itself chains to none (page 1043) */
    reg->ctrl_trig = flags | ((uint32_t) channel.treq << DMA_CH0_CTRL_TRIG_TREQ_SEL_LSB) |
                     ((uint32_t) channel.id << DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB) |
                     (DMA_CH0_CTRL_TRIG_DATA_SIZE_VALUE_SIZE_BYTE << DMA_CH0_CTRL_TRIG_DATA_SIZE_LSB) |
                     DMA_CH0_CTRL_TRIG_EN_BITS;
}

/**
 * Returns true after a bus error of the last sequence
 */
static inline bool dma_has_error(
    dma_channel_t channel)
{
    return (dma_hw->ch[channel.id].al1_ctrl & DMA_CH0_CTRL_TRIG_AHB_ERROR_BITS) != 0;
}

/**
 * Drops the counted requests of a channel that is not running. The DMA counts the requests of the peripheral, so the
 * count is wrong after another access to its FIFO (12.6.4.2, page 1017; page 1057)
 */
static inline void dma_clear_requests(
    dma_channel_t channel)
{
    dma_debug_hw->ch[channel.id].dbg_ctdreq = 0;
}
