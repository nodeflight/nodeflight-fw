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

#include "core/interface_types.h"
#include "platform/stm32/peripheral/timer_md.h"
#include "platform/stm32/resource/dma.h"

#include "stm32.h"

typedef struct timer_def_s timer_def_t;
typedef struct timer_if_s timer_if_t;

struct timer_def_s {
    TIM_TypeDef *reg;
    int32_t irqn;
    uint32_t compare_reg;
    uint32_t channel;
    uint32_t channel_n;
    uint8_t timer_id;   /* TIM resource id enumerated from 0 (TIM1 = id 0, TIM3 = id 2) */
    uint8_t channel_id; /* TIM resource id enumerated from 0 (TIM1 = id 0, TIM3 = id 2) */
};

/* The LL driver has no CH4N: channel 4 has no complementary output. TIMER_DEF needs a value for every channel; a
 * channel 4 option is never complementary, so timer.c never reads it. */
#ifndef LL_TIM_CHANNEL_CH4N
#define LL_TIM_CHANNEL_CH4N 0
#endif

#define TIMER_DEF(_TIMER_ID, _CH, _IRQN)                                                                      \
    (void *) &(const timer_def_t)                                                                             \
    {                                                                                                         \
        .reg = TIM##_TIMER_ID, .irqn = _IRQN, .compare_reg = (uint32_t) &TIM##_TIMER_ID->CCR##_CH,            \
        .channel = LL_TIM_CHANNEL_CH##_CH, .channel_n = LL_TIM_CHANNEL_CH##_CH##N, .timer_id = _TIMER_ID - 1, \
        .channel_id = _CH - 1,                                                                                \
    }

/* The callback of PWM_MODE_CYCLIC, as in if_pwm_cf_t */
typedef struct timer_cyclic_s {
    void (*update_values_cb)(
        uint32_t *values,
        void *storage);
    void *storage;
} timer_cyclic_t;

typedef enum timer_line_e {
    /* Nothing to receive: driven high until the first burst, released after receive() */
    TIMER_LINE_IDLE = 0,
    /* A burst is running */
    TIMER_LINE_SENDING,
    /* Released: an input, until the last burst on the timer is over */
    TIMER_LINE_RELEASED,
    /* An input whose edges the DMA stream stores */
    TIMER_LINE_CAPTURING
} timer_line_t;

/* The state of PWM_MODE_BURST_CAPTURE */
typedef struct timer_capture_s {
    /* Written by send() and receive() and by the interrupt of the DMA stream, which only acts on TIMER_LINE_SENDING */
    volatile timer_line_t line;
    /* The first edge has no width before it, so one more than the widths that receive() returns */
    uint16_t edges_count;
} timer_capture_t;

/* Defined here, not in timer.c: the generated timer_md.c takes its size */
struct timer_if_s {
    if_pwm_t header;
    timer_def_t def;

    const dma_stream_def_t *dma;
    /* The main block of the timer, private to timer.c */
    struct timer_s *timer;

    /* NULL until configured. A burst ends with pulses of width 0, which pulses_count includes: one in PWM_MODE_BURST,
     * two in PWM_MODE_BURST_CAPTURE, where the times of the captured edges replace the burst afterwards. */
    uint32_t *pulses;
    uint16_t pulses_count;

    /* The member of u in use follows from mode; PWM_MODE_BURST has none */
    if_pwm_mode_t mode;
    union {
        timer_cyclic_t cyclic;
        timer_capture_t capture;
    } u;
};
