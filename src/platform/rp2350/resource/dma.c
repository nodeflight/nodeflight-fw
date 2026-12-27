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

#include "platform/rp2350/resource/dma.h"
#include "core/interface.h"

#include "integration/rtos.h"

#include "RP2350.h"
#include "hardware/resets.h"

/* One interrupt serves all channels: the priority of the SPI, their only user */
#define DMA_IRQ_PRIORITY 5

#define DMA_NUM_CHANNELS 16

typedef struct dma_channel_state_s dma_channel_state_t;

struct dma_channel_state_s {
    dma_callback_t callback;
    void *storage;
};

/* Valid for the channels enabled in INTE0 */
static dma_channel_state_t dma_channel_state[DMA_NUM_CHANNELS];

bool dma_get_channel(
    const if_rs_t *rs,
    dma_channel_t *channel)
{
    uint8_t unit;
    uint16_t member;
    if (!if_rs_get_place(rs, &unit, &member)) {
        return false;
    }
    channel->id = member;
    channel->treq = rs->opt->attr;
    return true;
}

void dma_enable_irq(
    dma_channel_t channel,
    dma_callback_t callback,
    void *storage)
{
    /* Idempotent: the first channel takes the DMA out of reset */
    unreset_block_mask_wait_blocking(RESETS_RESET_DMA_BITS);

    dma_channel_state[channel.id] = (dma_channel_state_t) {.callback = callback, .storage = storage};
    rtos_compiler_barrier();
    hw_set_bits(&dma_hw->inte0, UINT32_C(1) << channel.id);

    NVIC_SetPriority(DMA_IRQ_0_IRQn, DMA_IRQ_PRIORITY);
    NVIC_EnableIRQ(DMA_IRQ_0_IRQn);
}

/*
 * The sequence of 12.6.8.3, pages 1021-1022: EN clear and no chaining, the abort, and the wait for the transfers in
 * flight, a few cycles. An abort can raise the interrupt of a channel (RP2350-E5, page 1357), so the flags are cleared
 * after it.
 */
void dma_abort_pair(
    dma_channel_t a,
    dma_channel_t b)
{
    uint32_t mask = (UINT32_C(1) << a.id) | (UINT32_C(1) << b.id);

    /* AL1_CTRL is not a trigger. The error flags clear with a write of 1 (page 1041) */
    dma_hw->ch[a.id].al1_ctrl = DMA_CH0_CTRL_TRIG_READ_ERROR_BITS | DMA_CH0_CTRL_TRIG_WRITE_ERROR_BITS |
                                ((uint32_t) a.id << DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB);
    dma_hw->ch[b.id].al1_ctrl = DMA_CH0_CTRL_TRIG_READ_ERROR_BITS | DMA_CH0_CTRL_TRIG_WRITE_ERROR_BITS |
                                ((uint32_t) b.id << DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB);
    dma_hw->abort = mask;
    while (dma_hw->abort & mask) {
    }
    dma_hw->ints0 = mask;
}

/* The flags are cleared first: a channel that a callback starts can end before the handler does */
void DMA_IRQ_0_Handler(
    void)
{
    uint32_t pending = dma_hw->ints0;
    dma_hw->ints0 = pending;

    while (pending != 0) {
        const dma_channel_state_t *state = &dma_channel_state[__builtin_ctz(pending)];
        pending &= pending - 1;
        state->callback(state->storage);
    }
}
