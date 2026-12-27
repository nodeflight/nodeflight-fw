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
#include "core/config.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "lib/clkdiv.h"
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

static uint32_t timer_get_period_ticks(const if_pwm_t *iface);

static int timer_send(
    if_pwm_t *iface,
    const uint32_t *widths);

static void timer_update_values_cb(
    const dma_stream_def_t *def,
    void *storage);

int timer_init(
    if_header_t *iface)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;

    if_pwm->header.configure = timer_configure;
    if_pwm->header.get_period_ticks = timer_get_period_ticks;
    if_pwm->header.send = timer_send;

    if_pwm->def = *((const timer_def_t *) if_pwm->header.header.peripheral->storage);
    if_pwm->timer = &timers[if_pwm->def.timer_id];
    if_pwm->pulses = NULL;
    if_pwm->pulses_count = 0;
    return 0;
}

/**
 * Sets up the counter, which the channels of a timer share: the first configure sets it, a later channel needs the same
 * clock and period
 *
 * The clock is the closest one that the prescaler has. The log shows the rate that results.
 *
 * @param wanted_hz Periods per second that the caller wants, for the log
 */
static int timer_configure_main_block(
    timer_if_t *if_pwm,
    uint32_t clock_hz,
    uint32_t period_ticks,
    uint32_t wanted_hz)
{
    timer_t *timer = if_pwm->timer;
    uint32_t source_hz = stm32_timer_clock_hz(if_pwm->def.reg);
    uint32_t divider;
    uint64_t rate_centihz;

    if (timer->reg != NULL) {
        if (timer->clock_hz != clock_hz || timer->period_ticks != period_ticks) {
            cf_error("Other rate on tim%d", if_pwm->def.timer_id + 1);
            return -1;
        }
        return 0;
    }
    if (!clkdiv_nearest(source_hz, clock_hz, &divider)) {
        cf_error("Rate too low for timer");
        return -1;
    }

    timer->reg = if_pwm->def.reg;
    timer->clock_hz = clock_hz;
    timer->period_ticks = period_ticks;

    LL_TIM_Init(
        timer->reg,
        &(LL_TIM_InitTypeDef) {
            .Prescaler = divider - 1,
            .CounterMode = LL_TIM_COUNTERMODE_UP,
            .Autoreload = timer->period_ticks - 1,
            .ClockDivision = LL_TIM_CLOCKDIVISION_DIV1,
            .RepetitionCounter = 0,
        });
    LL_TIM_EnableCounter(timer->reg);
    LL_TIM_EnableARRPreload(timer->reg);

    rate_centihz = clkdiv_rate_centihz(source_hz, divider, period_ticks);
    log_println(
        "[timer]: tim%d rate %lu.%02lu Hz, wanted %lu",
        if_pwm->def.timer_id + 1,
        (unsigned long) (rate_centihz / 100),
        (unsigned long) (rate_centihz % 100),
        (unsigned long) wanted_hz);
    return 0;
}

/**
 * Allocates the buffer at the first configure. The heap has no free, so a later configure reuses the buffer and cannot
 * change its size or the mode
 */
static int timer_configure_buffer(
    timer_if_t *if_pwm,
    if_pwm_mode_t mode,
    uint16_t pulses_count)
{
    if (if_pwm->pulses != NULL) {
        return (if_pwm->mode == mode && if_pwm->pulses_count == pulses_count) ? 0 : -1;
    }
    if_pwm->pulses = rtos_malloc(sizeof(uint32_t) * pulses_count);
    if_pwm->pulses_count = pulses_count;
    if_pwm->mode = mode;
    return 0;
}

static void timer_configure_output(
    timer_if_t *if_pwm)
{
    if_rs_t *pin = &if_pwm->header.header.rscs[TIMER_ARG_PIN];
    bool chxn = (pin->opt->attr & 0x0100) != 0;

    LL_TIM_OC_Init(
        if_pwm->def.reg,
        chxn ? if_pwm->def.channel_n : if_pwm->def.channel,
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

    gpio_configure_alternative(pin, LL_GPIO_PULL_NO);
}

static void timer_configure_dma(
    timer_if_t *if_pwm,
    uint32_t dma_mode)
{
    LL_DMA_Init(
        if_pwm->dma->reg,
        if_pwm->dma->stream,
        &(LL_DMA_InitTypeDef) {
            .PeriphOrM2MSrcAddress = if_pwm->def.compare_reg,
            .MemoryOrM2MDstAddress = (uint32_t) if_pwm->pulses,
            .Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH,
            .Mode = dma_mode,
            .PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT,
            .MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT,
            .PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_WORD,
            .MemoryOrM2MDstDataSize = LL_DMA_PDATAALIGN_WORD,
            .NbData = if_pwm->pulses_count,
            .Channel = if_pwm->header.header.rscs[TIMER_ARG_DMA].opt->attr << DMA_SxCR_CHSEL_Pos,
            .Priority = LL_DMA_PRIORITY_HIGH,
            .FIFOMode = LL_DMA_FIFOMODE_DISABLE,
            .FIFOThreshold = LL_DMA_FIFOTHRESHOLD_1_2,
            .MemBurst = LL_DMA_MBURST_SINGLE,
            .PeriphBurst = LL_DMA_PBURST_SINGLE,
        });
}

/* The enable bit CCxDE of the DMA request of the channel in DIER */
static inline uint32_t timer_dma_request_bit(
    const timer_if_t *if_pwm)
{
    return TIM_DIER_CC1DE << if_pwm->def.channel_id;
}

static int timer_configure_cyclic(
    timer_if_t *if_pwm,
    const if_pwm_cf_t *config)
{
    bool has_pin = !if_rs_is_none(&if_pwm->header.header.rscs[TIMER_ARG_PIN]);

    if (timer_configure_main_block(
            if_pwm,
            config->u.cyclic.clock_hz,
            config->u.cyclic.period_ticks,
            config->u.cyclic.clock_hz / config->u.cyclic.period_ticks) < 0 ||
        timer_configure_buffer(if_pwm, PWM_MODE_CYCLIC, config->u.cyclic.pulses_count) < 0) {
        return -1;
    }

    if_pwm->u.cyclic.update_values_cb = config->u.cyclic.update_values_cb;
    if_pwm->u.cyclic.storage = config->u.cyclic.storage;

    /* No DMA is only allowed for software controlled pulse width */
    if (config->u.cyclic.pulses_count != 1 && if_pwm->dma == NULL) {
        return -1;
    }

    if (has_pin) {
        timer_configure_output(if_pwm);
    }

    if (if_pwm->dma != NULL && has_pin) {
        /* DMA is used */
        timer_configure_dma(if_pwm, LL_DMA_MODE_CIRCULAR);
        dma_enable_irq(if_pwm->dma, TIMER_DMA_IRQ_PRIORITY, if_pwm);
        dma_set_transfer_complete_cb(if_pwm->dma, timer_update_values_cb);

        LL_DMA_EnableStream(if_pwm->dma->reg, if_pwm->dma->stream);
        SET_BIT(if_pwm->def.reg->DIER, timer_dma_request_bit(if_pwm));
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

static int timer_configure_burst(
    timer_if_t *if_pwm,
    const if_pwm_cf_t *config)
{
    uint32_t clock_hz = stm32_timer_clock_hz(if_pwm->def.reg);
    uint32_t period_ticks = (clock_hz + config->u.burst.frequency_hz / 2) / config->u.burst.frequency_hz;

    if (if_pwm->dma == NULL || if_rs_is_none(&if_pwm->header.header.rscs[TIMER_ARG_PIN])) {
        return -1;
    }
    /* The counter runs at the full clock of the timer, without a prescaler, and has 16 bits */
    if (period_ticks < 2 || period_ticks > UINT16_MAX) {
        return -1;
    }
    if (timer_configure_main_block(if_pwm, clock_hz, period_ticks, config->u.burst.frequency_hz) < 0 ||
        timer_configure_buffer(if_pwm, PWM_MODE_BURST, config->u.burst.pulses_count + 1) < 0) {
        return -1;
    }

    /* The update event requests the DMA transfer and loads the compare register from its preload register. So the
     * transfer has a whole period to write the next width, and a pulse never changes while it is sent. */
    LL_TIM_CC_SetDMAReqTrigger(if_pwm->def.reg, LL_TIM_CCDMAREQUEST_UPDATE);
    timer_configure_output(if_pwm);
    LL_TIM_OC_EnablePreload(if_pwm->def.reg, if_pwm->def.channel);
    timer_configure_dma(if_pwm, LL_DMA_MODE_NORMAL);
    return 0;
}

static int timer_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;

    if_pwm->dma = dma_get(&if_pwm->header.header.rscs[TIMER_ARG_DMA]);

    switch (config->mode) {
    case PWM_MODE_CYCLIC:
        return timer_configure_cyclic(if_pwm, config);

    case PWM_MODE_BURST:
        return timer_configure_burst(if_pwm, config);

    case PWM_MODE_BURST_CAPTURE: /* Not implemented */
        break;
    }
    return -1;
}

static uint32_t timer_get_period_ticks(
    const if_pwm_t *iface)
{
    return ((const timer_if_t *) iface)->timer->period_ticks;
}

static int timer_send(
    if_pwm_t *iface,
    const uint32_t *widths)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;
    const dma_stream_def_t *dma = if_pwm->dma;
    uint32_t request = timer_dma_request_bit(if_pwm);
    uint32_t *pulses = if_pwm->pulses;
    int count = if_pwm->pulses_count - 1;
    int i;

    /* The stream clears its enable bit after the last transfer */
    if (pulses == NULL || if_pwm->mode != PWM_MODE_BURST || LL_DMA_IsEnabledStream(dma->reg, dma->stream)) {
        return -1;
    }

    /* The last element stays 0, as rtos_malloc() left it: the line stays low after the burst. Copied by words: memcpy()
     * of the C library copies bytes. */
    for (i = 0; i < count; i++) {
        pulses[i] = widths[i];
    }

    /* The timer keeps a request that no transfer served. It is dropped by disabling the request: served late, it could
     * write the first two widths within one period. DIER is shared with the other channels of the timer, which may send
     * from another schedule. */
    rtos_critical_enter();
    CLEAR_BIT(if_pwm->def.reg->DIER, request);
    rtos_critical_exit();

    dma_clear_flags(dma);
    LL_DMA_SetDataLength(dma->reg, dma->stream, if_pwm->pulses_count);
    /* The widths reach the memory before the stream reads them */
    __DMB();
    LL_DMA_EnableStream(dma->reg, dma->stream);

    rtos_critical_enter();
    SET_BIT(if_pwm->def.reg->DIER, request);
    rtos_critical_exit();
    return 0;
}

static void timer_update_values_cb(
    const dma_stream_def_t *def,
    void *storage)
{
    timer_if_t *if_pwm = storage;
    if_pwm->u.cyclic.update_values_cb(if_pwm->pulses, if_pwm->u.cyclic.storage);
}

static void timer_irqhandler(
    timer_t *timer)
{
    timer_if_t *if_pwm;
    uint32_t value;

    /* Two timers share an interrupt, and one of them may not be set up */
    if (timer->reg != NULL && LL_TIM_IsActiveFlag_UPDATE(timer->reg)) {
        LL_TIM_ClearFlag_UPDATE(timer->reg);

        if_pwm = timer->no_dma_channel[0];
        if (if_pwm != NULL) {
            if_pwm->u.cyclic.update_values_cb(&value, if_pwm->u.cyclic.storage);
            LL_TIM_OC_SetCompareCH1(if_pwm->def.reg, value);
        }

        if_pwm = timer->no_dma_channel[1];
        if (if_pwm != NULL) {
            if_pwm->u.cyclic.update_values_cb(&value, if_pwm->u.cyclic.storage);
            LL_TIM_OC_SetCompareCH2(if_pwm->def.reg, value);
        }

        if_pwm = timer->no_dma_channel[2];
        if (if_pwm != NULL) {
            if_pwm->u.cyclic.update_values_cb(&value, if_pwm->u.cyclic.storage);
            LL_TIM_OC_SetCompareCH3(if_pwm->def.reg, value);
        }

        if_pwm = timer->no_dma_channel[3];
        if (if_pwm != NULL) {
            if_pwm->u.cyclic.update_values_cb(&value, if_pwm->u.cyclic.storage);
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
