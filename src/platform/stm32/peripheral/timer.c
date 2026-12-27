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

#include "stm32.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "core/interface_types.h"
#include "platform/stm32/resource/dma.h"
#include "platform/stm32/peripheral/timer.h"
#include "platform/stm32/resource/gpio.h"
#include "peripheral_index.h"
#include "systime.h"

#include "integration/rtos.h"

#include <stddef.h>

#define TIMER_DMA_IRQ_PRIORITY 9

typedef struct timer_s timer_t;

/* Configuration of the timer main block. Multiple channels must use the same main block config */
struct timer_s {
    TIM_TypeDef *reg;
    uint32_t clock_hz;
    uint32_t period_ticks;

    timer_if_t *no_dma_channel[4];
};

static timer_t timers[PERIPHERAL_INDEX_TIMER_UNITS] = {0};

static int timer_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config);

static void timer_update_values_cb(
    const dma_stream_def_t *def,
    void *storage);

int timer_init(
    if_header_t *iface)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;

    if_pwm->header.configure = timer_configure;

    if_pwm->def = *((const timer_def_t *) if_pwm->header.header.peripheral->storage);
    if_pwm->timer = &timers[if_pwm->def.timer_id];
    if_pwm->pulses = NULL;
    if_pwm->pulses_count = 0;
    return 0;
}

static void timer_configure_main_block(
    timer_t *timer,
    const if_pwm_cf_t *config)
{
    timer->clock_hz = config->clock_hz;
    timer->period_ticks = config->period_ticks;

    LL_TIM_Init(
        timer->reg,
        &(LL_TIM_InitTypeDef) {
            .Prescaler = (stm32_timer_clock_hz(timer->reg) / timer->clock_hz) - 1, /* Prescale down to 1us */
            .CounterMode = LL_TIM_COUNTERMODE_UP,
            .Autoreload = timer->period_ticks - 1,
            .ClockDivision = LL_TIM_CLOCKDIVISION_DIV1,
            .RepetitionCounter = 0,
        });
    LL_TIM_EnableCounter(timer->reg);
    LL_TIM_EnableARRPreload(timer->reg);
}

int timer_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;
    if_rs_t *rscs = if_pwm->header.header.rscs;

    /* The channels of a timer share its counter: the first configure sets it up, a later channel needs the same clock
     * and period */
    if (if_pwm->timer->reg == NULL) {
        if_pwm->timer->reg = if_pwm->def.reg;
        timer_configure_main_block(if_pwm->timer, config);
    }

    if (if_pwm->timer->clock_hz != config->clock_hz || if_pwm->timer->period_ticks != config->period_ticks) {
        return -1;
    }

    /* The heap has no free. The buffer is allocated at the first configure and reused; the DMA stream points at it,
     * so a different size cannot be served. */
    if (if_pwm->pulses == NULL) {
        if_pwm->pulses = rtos_malloc(sizeof(uint32_t) * config->pulses_count);
        if_pwm->pulses_count = config->pulses_count;
    } else if (if_pwm->pulses_count != config->pulses_count) {
        return -1;
    }

    if_pwm->update_values_cb = config->update_values_cb;
    if_pwm->storage = config->storage;
    if_pwm->dma = dma_get(&rscs[TIMER_ARG_DMA]);

    /* No DMA is only allowed for software controlled pulse width */
    if (config->pulses_count != 1 && if_pwm->dma == NULL) {
        return -1;
    }

    if (!if_rs_is_none(&rscs[TIMER_ARG_PIN])) {
        bool chxn = (rscs[TIMER_ARG_PIN].opt->attr & 0x0100) != 0;

        uint32_t channel = chxn ? if_pwm->def.channel_n : if_pwm->def.channel;

        LL_TIM_OC_Init(
            if_pwm->def.reg,
            channel,
            &(LL_TIM_OC_InitTypeDef) {
                .OCMode = LL_TIM_OCMODE_PWM1,
                .CompareValue = 0,
                .OCState = chxn ? LL_TIM_OCSTATE_DISABLE : LL_TIM_OCSTATE_ENABLE,
                .OCPolarity = LL_TIM_OCPOLARITY_HIGH,
                .OCIdleState = LL_TIM_OCIDLESTATE_LOW,
                .OCNState = chxn ? LL_TIM_OCSTATE_ENABLE : LL_TIM_OCSTATE_DISABLE,
                .OCNPolarity = LL_TIM_OCPOLARITY_HIGH,
                .OCNIdleState = LL_TIM_OCIDLESTATE_LOW,
            });

        /* A timer with a break input holds all its outputs off until MOE is set */
        if (IS_TIM_BREAK_INSTANCE(if_pwm->def.reg)) {
            LL_TIM_EnableAllOutputs(if_pwm->def.reg);
        }

        gpio_configure_alternative(&rscs[TIMER_ARG_PIN], LL_GPIO_PULL_NO);
    }

    if (if_pwm->dma != NULL && !if_rs_is_none(&rscs[TIMER_ARG_PIN])) {
        /* DMA is used */

        LL_DMA_Init(
            if_pwm->dma->reg,
            if_pwm->dma->stream,
            &(LL_DMA_InitTypeDef) {
                .PeriphOrM2MSrcAddress = if_pwm->def.compare_reg,
                .MemoryOrM2MDstAddress = (uint32_t) if_pwm->pulses,
                .Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH,
                .Mode = LL_DMA_MODE_CIRCULAR,
                .PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT,
                .MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT,
                .PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_WORD,
                .MemoryOrM2MDstDataSize = LL_DMA_PDATAALIGN_WORD,
                .NbData = if_pwm->pulses_count,
                .Channel = rscs[TIMER_ARG_DMA].opt->attr << DMA_SxCR_CHSEL_Pos,
                .Priority = LL_DMA_PRIORITY_HIGH,
                .FIFOMode = LL_DMA_FIFOMODE_DISABLE,
                .FIFOThreshold = LL_DMA_FIFOTHRESHOLD_1_2,
                .MemBurst = LL_DMA_MBURST_SINGLE,
                .PeriphBurst = LL_DMA_PBURST_SINGLE,
            });

        dma_enable_irq(if_pwm->dma, TIMER_DMA_IRQ_PRIORITY, if_pwm);
        dma_set_transfer_complete_cb(if_pwm->dma, timer_update_values_cb);

        LL_DMA_EnableStream(if_pwm->dma->reg, if_pwm->dma->stream);

        switch (if_pwm->def.channel) {
        case LL_TIM_CHANNEL_CH1:
            LL_TIM_EnableDMAReq_CC1(if_pwm->def.reg);
            break;

        case LL_TIM_CHANNEL_CH2:
            LL_TIM_EnableDMAReq_CC2(if_pwm->def.reg);
            break;

        case LL_TIM_CHANNEL_CH3:
            LL_TIM_EnableDMAReq_CC3(if_pwm->def.reg);
            break;

        case LL_TIM_CHANNEL_CH4:
            LL_TIM_EnableDMAReq_CC4(if_pwm->def.reg);
            break;
        }
    } else {
        /* Single value - no DMA mode, sync values on interrupt, but don't enable IRQ if not used */
        LL_TIM_EnableIT_UPDATE(if_pwm->def.reg);
        NVIC_SetPriority(if_pwm->def.irqn, TIMER_DMA_IRQ_PRIORITY);
        NVIC_EnableIRQ(if_pwm->def.irqn);

        /* register as to be updated statically */
        if_pwm->timer->no_dma_channel[if_pwm->def.channel_id] = if_pwm;
    }

    return 0;
}

static void timer_update_values_cb(
    const dma_stream_def_t *def,
    void *storage)
{
    timer_if_t *if_pwm = storage;
    if_pwm->update_values_cb(if_pwm->pulses, if_pwm->storage);
}

static void timer_irqhandler(
    timer_t *timer)
{
    timer_if_t *if_pwm;
    uint32_t value;

    if (LL_TIM_IsActiveFlag_UPDATE(timer->reg)) {
        LL_TIM_ClearFlag_UPDATE(timer->reg);

        if_pwm = timer->no_dma_channel[0];
        if (if_pwm != NULL) {
            if_pwm->update_values_cb(&value, if_pwm->storage);
            LL_TIM_OC_SetCompareCH1(if_pwm->def.reg, value);
        }

        if_pwm = timer->no_dma_channel[1];
        if (if_pwm != NULL) {
            if_pwm->update_values_cb(&value, if_pwm->storage);
            LL_TIM_OC_SetCompareCH2(if_pwm->def.reg, value);
        }

        if_pwm = timer->no_dma_channel[2];
        if (if_pwm != NULL) {
            if_pwm->update_values_cb(&value, if_pwm->storage);
            LL_TIM_OC_SetCompareCH3(if_pwm->def.reg, value);
        }

        if_pwm = timer->no_dma_channel[3];
        if (if_pwm != NULL) {
            if_pwm->update_values_cb(&value, if_pwm->storage);
            LL_TIM_OC_SetCompareCH4(if_pwm->def.reg, value);
        }
    }
}

void TIM1_UP_TIM10_IRQHandler(
    void)
{
    timer_irqhandler(&timers[0]);
    timer_irqhandler(&timers[9]);
}
void TIM2_IRQHandler(
    void)
{
    timer_irqhandler(&timers[1]);
}
void TIM3_IRQHandler(
    void)
{
    timer_irqhandler(&timers[2]);
}
void TIM4_IRQHandler(
    void)
{
    timer_irqhandler(&timers[3]);
}
void TIM5_IRQHandler(
    void)
{
    timer_irqhandler(&timers[4]);
}
/* TIM6 and TIM7, the basic timers, have no channels and no instances. The system time (systime.c) runs on TIM7, or on
 * TIM11 where the chip has no TIM7. */
/* TIM8 and TIM12 to TIM14: not on the F411 */
#if defined(TIM8)
void TIM8_UP_TIM13_IRQHandler(
    void)
{
    timer_irqhandler(&timers[7]);
    timer_irqhandler(&timers[12]);
}
#endif
void TIM1_BRK_TIM9_IRQHandler(
    void)
{
    timer_irqhandler(&timers[8]);
}
/* Where TIM11 is the system time, systime.c has the handler (systime.h) */
#if !defined(SYSTIME_ON_TIM11)
void TIM1_TRG_COM_TIM11_IRQHandler(
    void)
{
    timer_irqhandler(&timers[10]);
}
#endif
#if defined(TIM8)
void TIM8_BRK_TIM12_IRQHandler(
    void)
{
    timer_irqhandler(&timers[11]);
}
void TIM8_TRG_COM_TIM14_IRQHandler(
    void)
{
    timer_irqhandler(&timers[13]);
}
#endif
