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
#include "target/stm32f/resource/dma.h"
#include "target/stm32f/peripheral/timer.h"
#include "target/stm32f/resource/gpio.h"
#include "peripheral_index.h"
#include "systime.h"

#include "integration/fast_code.h"
#include "integration/rtos.h"
#include "integration/task_memory.h"

#include <stddef.h>

#define TIMER_DMA_IRQ_PRIORITY 9
#define TIMER_CHANNELS         4

/* The prescaler has 16 bits and counts from 0 */
#define TIMER_DIVIDER_MAX UINT32_C(65536)

/* Pulses of width 0 at the end of a burst. The first is written while the last pulse of the burst runs. With a second
 * one, the transfer is complete when the last pulse is over. */
#define TIMER_BURST_END         1
#define TIMER_BURST_CAPTURE_END 2

/* Pulses that the counter counts while it captures: the longest time between two edges that is not ambiguous */
#define TIMER_CAPTURE_PULSES 4

typedef struct timer_s timer_t;

typedef enum timer_use_e {
    /* The counter keeps its period: PWM_MODE_CYCLIC, PWM_MODE_TICK and PWM_MODE_BURST */
    TIMER_USE_OUTPUT = 0,
    /* The counter has two periods in turn: PWM_MODE_BURST_CAPTURE */
    TIMER_USE_CAPTURE
} timer_use_t;

/* Configuration of the timer main block. Multiple channels must use the same main block config */
struct timer_s {
    /* NULL until configured */
    TIM_TypeDef *reg;
    /* Wanted periods per second */
    uint32_t frequency_hz;
    /* The period is that of a pulse. While it captures, the counter runs for TIMER_CAPTURE_PULSES of them */
    clkdiv_t clkdiv;

    timer_use_t use;
    union {
        struct {
            /* The channels in PWM_MODE_TICK, read by the interrupt */
            timer_if_t *volatile ticks[TIMER_CHANNELS];
        } output;
        struct {
            timer_if_t *channels[TIMER_CHANNELS];
            /* Channels in TIMER_LINE_SENDING */
            uint8_t sending;
        } capture;
    } u;
};

static timer_t timers[PERIPHERAL_INDEX_TIMER_UNITS] = {0};

static int timer_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config);

static uint32_t timer_get_period_ticks(const if_pwm_t *iface);

static float timer_get_period_sec(const if_pwm_t *iface);

static void timer_set_width(
    if_pwm_t *iface,
    uint32_t width);

static int timer_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count);

static int timer_receive(
    if_pwm_t *iface,
    uint32_t *widths,
    uint16_t count);

static void timer_hold_low(if_pwm_t *iface);

static void timer_burst_end_cb(
    const dma_stream_def_t *def,
    void *storage);

int timer_init(
    if_header_t *iface)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;

    if_pwm->header.configure = timer_configure;
    if_pwm->header.get_period_ticks = timer_get_period_ticks;
    if_pwm->header.get_period_sec = timer_get_period_sec;
    if_pwm->header.set_width = timer_set_width;
    if_pwm->header.send = timer_send;
    if_pwm->header.receive = timer_receive;
    if_pwm->header.hold_low = timer_hold_low;

    if_pwm->def = *((const timer_def_t *) if_pwm->header.header.peripheral->storage);
    if_pwm->timer = &timers[if_pwm->def.timer_id];
    if_pwm->pulses = NULL;
    if_pwm->pulses_count = 0;
    if_pwm->configured = false;
    return 0;
}

/**
 * Sets up the counter, which the channels of a timer share: the first configure sets it, a later channel needs the same
 * use and rate, and a divider and a period in its range
 *
 * The rate is the closest one that the prescaler and the period have. The log shows it.
 */
static int timer_configure_main_block(
    timer_if_t *if_pwm,
    timer_use_t use,
    uint32_t frequency_hz,
    const clkdiv_range_t *range)
{
    timer_t *timer = if_pwm->timer;
    uint32_t source_hz = stm32_timer_clock_hz(if_pwm->def.reg);
    uint64_t rate_centihz;

    if (timer->reg != NULL) {
        if (timer->use != use) {
            cf_error("Other mode on tim%d", if_pwm->def.timer_id + 1);
            return -1;
        }
        if (timer->frequency_hz != frequency_hz || !clkdiv_is_in_range(&timer->clkdiv, range)) {
            cf_error("Other rate on tim%d", if_pwm->def.timer_id + 1);
            return -1;
        }
        return 0;
    }
    if (!clkdiv_find(source_hz, frequency_hz, range, &timer->clkdiv)) {
        cf_error("No rate %lu on tim%d", (unsigned long) frequency_hz, if_pwm->def.timer_id + 1);
        return -1;
    }

    timer->reg = if_pwm->def.reg;
    timer->frequency_hz = frequency_hz;
    timer->use = use;

    LL_TIM_Init(
        timer->reg,
        &(LL_TIM_InitTypeDef) {
            .Prescaler = timer->clkdiv.divider - 1,
            .CounterMode = LL_TIM_COUNTERMODE_UP,
            .Autoreload = timer->clkdiv.period_ticks - 1,
            .ClockDivision = LL_TIM_CLOCKDIVISION_DIV1,
            .RepetitionCounter = 0,
        });
    LL_TIM_EnableCounter(timer->reg);
    LL_TIM_EnableARRPreload(timer->reg);

    rate_centihz = clkdiv_rate_centihz(source_hz, &timer->clkdiv);
    log_synced_println(
        "[timer]: tim%d rate %lu.%02lu Hz, wanted %lu",
        if_pwm->def.timer_id + 1,
        (unsigned long) (rate_centihz / 100),
        (unsigned long) (rate_centihz % 100),
        (unsigned long) frequency_hz);
    return 0;
}

/**
 * Allocates the buffer at the first configure. The heap has no free, so a later configure reuses the buffer and cannot
 * change its size
 *
 * @param buffer_count words of the buffer, pulses_count or more
 */
static int timer_configure_buffer(
    timer_if_t *if_pwm,
    uint16_t pulses_count,
    uint16_t buffer_count)
{
    if (if_pwm->pulses != NULL) {
        return if_pwm->pulses_count == pulses_count ? 0 : -1;
    }
    if (rtos_alloc((void **) &if_pwm->pulses, sizeof(uint32_t) * buffer_count) < 0) {
        return -1;
    }
    if_pwm->pulses_count = pulses_count;
    return 0;
}

/* The pin is the complementary output CHxN of the channel */
static bool timer_is_complementary(
    const timer_if_t *if_pwm)
{
    return (if_pwm->header.header.rscs[TIMER_ARG_PIN].opt->attr & 0x0100) != 0;
}

/**
 * @param polarity LL_TIM_OCPOLARITY_HIGH for a line that is low between the pulses, or LL_TIM_OCPOLARITY_LOW
 * @param pull pull resistor of the pin, which the line has while it is released
 */
static void timer_configure_output(
    timer_if_t *if_pwm,
    uint32_t polarity,
    uint32_t pull)
{
    if_rs_t *pin = &if_pwm->header.header.rscs[TIMER_ARG_PIN];
    bool chxn = timer_is_complementary(if_pwm);

    LL_TIM_OC_Init(
        if_pwm->def.reg,
        chxn ? if_pwm->def.channel_n : if_pwm->def.channel,
        &(LL_TIM_OC_InitTypeDef) {
            .OCMode = LL_TIM_OCMODE_PWM1,
            .CompareValue = 0,
            .OCState = chxn ? LL_TIM_OCSTATE_DISABLE : LL_TIM_OCSTATE_ENABLE,
            .OCPolarity = polarity,
            .OCIdleState = LL_TIM_OCIDLESTATE_LOW,
            .OCNState = chxn ? LL_TIM_OCSTATE_ENABLE : LL_TIM_OCSTATE_DISABLE,
            .OCNPolarity = LL_TIM_OCPOLARITY_HIGH,
            .OCNIdleState = LL_TIM_OCIDLESTATE_LOW,
        });

    /* A timer with a break input holds all its outputs off until MOE is set */
    if (IS_TIM_BREAK_INSTANCE(if_pwm->def.reg)) {
        LL_TIM_EnableAllOutputs(if_pwm->def.reg);
    }

    gpio_configure_alternative(pin, pull);
}

static void timer_configure_dma(
    timer_if_t *if_pwm)
{
    LL_DMA_Init(
        if_pwm->dma->reg,
        if_pwm->dma->stream,
        &(LL_DMA_InitTypeDef) {
            .PeriphOrM2MSrcAddress = if_pwm->def.compare_reg,
            .MemoryOrM2MDstAddress = (uint32_t) if_pwm->pulses,
            .Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH,
            .Mode = LL_DMA_MODE_NORMAL,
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

/**
 * Sets up a counter with a constant period, and the pin low
 */
static int timer_configure_period(
    timer_if_t *if_pwm,
    uint32_t frequency_hz,
    uint32_t period_ticks_min)
{
    if (timer_configure_main_block(
            if_pwm,
            TIMER_USE_OUTPUT,
            frequency_hz,
            &(const clkdiv_range_t) {
                .divider_min = 1,
                .divider_max = TIMER_DIVIDER_MAX,
                .period_ticks_min = period_ticks_min,
                .period_ticks_max = UINT16_MAX,
            }) < 0) {
        return -1;
    }
    if (!if_rs_is_none(&if_pwm->header.header.rscs[TIMER_ARG_PIN])) {
        timer_configure_output(if_pwm, LL_TIM_OCPOLARITY_HIGH, LL_GPIO_PULL_NO);
        /* A task writes the width at any time: without the preload, a write during a pulse cuts it or adds one */
        LL_TIM_OC_EnablePreload(if_pwm->def.reg, if_pwm->def.channel);
    }
    return 0;
}

static int timer_configure_tick(
    timer_if_t *if_pwm,
    const if_pwm_cf_t *config)
{
    timer_if_t *volatile *tick = &if_pwm->timer->u.output.ticks[if_pwm->def.channel_id];

    if (timer_configure_period(if_pwm, config->u.tick.frequency_hz, config->u.tick.period_ticks_min) < 0) {
        return -1;
    }
    /* The interrupt leaves the channel alone while its event changes */
    *tick = NULL;
    rtos_compiler_barrier();
    if_pwm->u.tick = config->u.tick.trigger;
    rtos_compiler_barrier();
    *tick = if_pwm;

    LL_TIM_EnableIT_UPDATE(if_pwm->def.reg);
    NVIC_SetPriority(if_pwm->def.irqn, TIMER_DMA_IRQ_PRIORITY);
    NVIC_EnableIRQ(if_pwm->def.irqn);
    return 0;
}

/**
 * Sets up what both burst modes have
 *
 * @param pulses_count pulses of the burst with those of width 0 at its end
 * @param buffer_count words of the buffer
 * @param polarity as in timer_configure_output()
 */
static int timer_configure_burst(
    timer_if_t *if_pwm,
    if_pwm_mode_t mode,
    uint32_t frequency_hz,
    uint16_t pulses_count,
    uint16_t buffer_count,
    uint32_t polarity)
{
    bool capture = mode == PWM_MODE_BURST_CAPTURE;

    if (if_pwm->dma == NULL || if_rs_is_none(&if_pwm->header.header.rscs[TIMER_ARG_PIN])) {
        return -1;
    }
    /* The counter runs at the full clock of the timer, without a prescaler, and has 16 bits */
    if (timer_configure_main_block(
            if_pwm,
            capture ? TIMER_USE_CAPTURE : TIMER_USE_OUTPUT,
            frequency_hz,
            &(const clkdiv_range_t) {
                .divider_min = 1,
                .divider_max = 1,
                .period_ticks_min = 2,
                .period_ticks_max = UINT16_MAX / (capture ? TIMER_CAPTURE_PULSES : 1),
            }) < 0 ||
        timer_configure_buffer(if_pwm, pulses_count, buffer_count) < 0) {
        return -1;
    }

    /* The update event requests the DMA transfer and loads the compare register from its preload register. So the
     * transfer has a whole period to write the next width, and a pulse never changes while it is sent. */
    LL_TIM_CC_SetDMAReqTrigger(if_pwm->def.reg, LL_TIM_CCDMAREQUEST_UPDATE);
    timer_configure_output(if_pwm, polarity, capture ? LL_GPIO_PULL_UP : LL_GPIO_PULL_NO);
    LL_TIM_OC_EnablePreload(if_pwm->def.reg, if_pwm->def.channel);
    timer_configure_dma(if_pwm);
    return 0;
}

static int timer_configure_capture(
    timer_if_t *if_pwm,
    const if_pwm_cf_t *config)
{
    const if_pwm_burst_cf_t *burst = &config->u.burst_capture.burst;
    uint16_t pulses_count = burst->pulses_count + TIMER_BURST_CAPTURE_END;
    uint16_t edges_count = config->u.burst_capture.widths_count + 1;

    /* A complementary output has no input. The buffer fits one configuration. */
    if (timer_is_complementary(if_pwm) || if_pwm->pulses != NULL) {
        return -1;
    }
    if (timer_configure_burst(
            if_pwm,
            PWM_MODE_BURST_CAPTURE,
            burst->frequency_hz,
            pulses_count,
            pulses_count > edges_count ? pulses_count : edges_count,
            LL_TIM_OCPOLARITY_LOW) < 0) {
        return -1;
    }

    if_pwm->u.capture.line = TIMER_LINE_IDLE;
    if_pwm->u.capture.edges_count = edges_count;
    if_pwm->timer->u.capture.channels[if_pwm->def.channel_id] = if_pwm;

    dma_enable_irq(if_pwm->dma, TIMER_DMA_IRQ_PRIORITY, if_pwm);
    dma_set_transfer_complete_cb(if_pwm->dma, timer_burst_end_cb);
    /* An error stops the stream too, and the other channels of the timer wait for the end of this burst */
    dma_set_transfer_error_cb(if_pwm->dma, timer_burst_end_cb);
    return 0;
}

static int timer_configure_mode(
    timer_if_t *if_pwm,
    const if_pwm_cf_t *config)
{
    if_pwm->dma = dma_get(&if_pwm->header.header.rscs[TIMER_ARG_DMA]);

    switch (config->mode) {
    case PWM_MODE_CYCLIC:
        return timer_configure_period(if_pwm, config->u.cyclic.frequency_hz, config->u.cyclic.period_ticks_min);

    case PWM_MODE_TICK:
        return timer_configure_tick(if_pwm, config);

    case PWM_MODE_BURST:
        return timer_configure_burst(
            if_pwm,
            PWM_MODE_BURST,
            config->u.burst.frequency_hz,
            config->u.burst.pulses_count + TIMER_BURST_END,
            config->u.burst.pulses_count + TIMER_BURST_END,
            LL_TIM_OCPOLARITY_HIGH);

    case PWM_MODE_BURST_CAPTURE:
        return timer_configure_capture(if_pwm, config);
    }
    return -1;
}

static int timer_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;

    /* A later configure cannot change the mode */
    if ((if_pwm->configured && if_pwm->mode != config->mode) || timer_configure_mode(if_pwm, config) < 0) {
        return -1;
    }
    if_pwm->mode = config->mode;
    if_pwm->configured = true;
    return 0;
}

static uint32_t timer_get_period_ticks(
    const if_pwm_t *iface)
{
    return ((const timer_if_t *) iface)->timer->clkdiv.period_ticks;
}

static float timer_get_period_sec(
    const if_pwm_t *iface)
{
    const timer_t *timer = ((const timer_if_t *) iface)->timer;

    return clkdiv_period_sec(stm32_timer_clock_hz(timer->reg), &timer->clkdiv);
}

/* The compare register has a preload register: the timer takes the width over at the start of a period */
static void timer_set_width(
    if_pwm_t *iface,
    uint32_t width)
{
    /* The register has 16 bits in most timers, and no period is longer than UINT16_MAX: that is a constant high */
    *(volatile uint32_t *) ((timer_if_t *) iface)->def.compare_reg = width < UINT16_MAX ? width : UINT16_MAX;
}

/**
 * Sets the period of the counter and starts it over
 *
 * The preload register of the period would else delay the change to the end of the running period.
 */
static void timer_restart_counter(
    const timer_t *timer,
    uint32_t period_ticks)
{
    LL_TIM_SetAutoReload(timer->reg, period_ticks - 1);
    LL_TIM_GenerateEvent_UPDATE(timer->reg);
}

/**
 * Drives the line high, from any state
 *
 * A capture leaves its time in the shadow of the compare register (RM0431 rev 5 page 630), which would send a pulse. So
 * the output is forced to its idle level until the register is 0, without preload.
 */
static void timer_drive_line(
    const timer_if_t *if_pwm)
{
    TIM_TypeDef *reg = if_pwm->def.reg;
    uint32_t channel = if_pwm->def.channel;

    /* The selection of input or output is only writable while the channel is off */
    LL_TIM_CC_DisableChannel(reg, channel);
    LL_TIM_IC_Config(reg, channel, 0);
    LL_TIM_OC_SetMode(reg, channel, LL_TIM_OCMODE_FORCED_INACTIVE);
    LL_TIM_OC_SetPolarity(reg, channel, LL_TIM_OCPOLARITY_LOW);
    *(volatile uint32_t *) if_pwm->def.compare_reg = 0;
    LL_TIM_CC_EnableChannel(reg, channel);
    LL_TIM_OC_SetMode(reg, channel, LL_TIM_OCMODE_PWM1);
    LL_TIM_OC_EnablePreload(reg, channel);
}

/* Turns the channel into an input for both edges; the pull-up of the pin holds the line high */
static void timer_release_line(
    const timer_if_t *if_pwm)
{
    TIM_TypeDef *reg = if_pwm->def.reg;
    uint32_t channel = if_pwm->def.channel;

    LL_TIM_CC_DisableChannel(reg, channel);
    LL_TIM_OC_DisablePreload(reg, channel);
    LL_TIM_IC_Config(
        reg,
        channel,
        LL_TIM_ACTIVEINPUT_DIRECTTI | LL_TIM_ICPSC_DIV1 | LL_TIM_IC_FILTER_FDIV1_N8 | LL_TIM_IC_POLARITY_BOTHEDGE);
    LL_TIM_CC_EnableChannel(reg, channel);
}

/**
 * Starts the capture on the released channels, after the last burst on the timer. Called from the interrupt
 *
 * The channels turn together: they share the period of the counter and the event that requests the DMA transfers.
 */
static void timer_start_capture(
    timer_t *timer)
{
    uint32_t requests = 0;
    int i;

    LL_TIM_CC_SetDMAReqTrigger(timer->reg, LL_TIM_CCDMAREQUEST_CC);
    timer_restart_counter(timer, timer->clkdiv.period_ticks * TIMER_CAPTURE_PULSES);

    for (i = 0; i < TIMER_CHANNELS; i++) {
        timer_if_t *if_pwm = timer->u.capture.channels[i];

        if (if_pwm == NULL || if_pwm->u.capture.line != TIMER_LINE_RELEASED) {
            continue;
        }
        LL_DMA_SetDataTransferDirection(if_pwm->dma->reg, if_pwm->dma->stream, LL_DMA_DIRECTION_PERIPH_TO_MEMORY);
        LL_DMA_SetDataLength(if_pwm->dma->reg, if_pwm->dma->stream, if_pwm->u.capture.edges_count);
        dma_clear_flags(if_pwm->dma);
        LL_DMA_EnableStream(if_pwm->dma->reg, if_pwm->dma->stream);
        if_pwm->u.capture.line = TIMER_LINE_CAPTURING;
        requests |= timer_dma_request_bit(if_pwm);
    }
    SET_BIT(timer->reg->DIER, requests);
}

/**
 * Ends the capture of a channel, if there is one. Called with interrupts masked
 *
 * @return the edges that are in the buffer
 */
static int timer_stop_capture(
    timer_if_t *if_pwm)
{
    const dma_stream_def_t *dma = if_pwm->dma;

    if (if_pwm->u.capture.line != TIMER_LINE_CAPTURING) {
        return 0;
    }
    CLEAR_BIT(if_pwm->def.reg->DIER, timer_dma_request_bit(if_pwm));
    LL_DMA_DisableStream(dma->reg, dma->stream);
    /* A running transfer ends first */
    while (LL_DMA_IsEnabledStream(dma->reg, dma->stream)) {
    }
    /* The stop sets the flag of a complete transfer, which would end the next burst at its start */
    dma_clear_flags(dma);
    if_pwm->u.capture.line = TIMER_LINE_IDLE;
    return if_pwm->u.capture.edges_count - LL_DMA_GetDataLength(dma->reg, dma->stream);
}

/* Prepares a burst with capture. The first burst on the timer turns all its channels from receiving to sending */
static void timer_prepare_burst_capture(
    timer_if_t *if_pwm)
{
    timer_t *timer = if_pwm->timer;

    rtos_critical_enter();
    timer_stop_capture(if_pwm);
    if (timer->u.capture.sending == 0) {
        /* The other channels keep the edges that they have. Without a request, their streams stand still. */
        CLEAR_BIT(timer->reg->DIER, TIM_DIER_CC1DE | TIM_DIER_CC2DE | TIM_DIER_CC3DE | TIM_DIER_CC4DE);
        LL_TIM_CC_SetDMAReqTrigger(timer->reg, LL_TIM_CCDMAREQUEST_UPDATE);
        timer_restart_counter(timer, timer->clkdiv.period_ticks);
    }
    timer->u.capture.sending++;
    if_pwm->u.capture.line = TIMER_LINE_SENDING;
    timer_drive_line(if_pwm);
    rtos_critical_exit();

    LL_DMA_SetDataTransferDirection(if_pwm->dma->reg, if_pwm->dma->stream, LL_DMA_DIRECTION_MEMORY_TO_PERIPH);
}

/* A burst is running, or its end is not handled yet */
static bool timer_is_sending(
    const timer_if_t *if_pwm)
{
    if (if_pwm->mode == PWM_MODE_BURST_CAPTURE) {
        return if_pwm->u.capture.line == TIMER_LINE_SENDING;
    }
    /* The stream clears its enable bit after the last transfer */
    return LL_DMA_IsEnabledStream(if_pwm->dma->reg, if_pwm->dma->stream);
}

FAST_CODE static int timer_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;
    const dma_stream_def_t *dma = if_pwm->dma;
    uint32_t request = timer_dma_request_bit(if_pwm);
    uint32_t *pulses = if_pwm->pulses;
    int end = if_pwm->mode == PWM_MODE_BURST_CAPTURE ? TIMER_BURST_CAPTURE_END : TIMER_BURST_END;
    int i;

    if (pulses == NULL || count != if_pwm->pulses_count - end || timer_is_sending(if_pwm)) {
        return -1;
    }
    if (if_pwm->mode == PWM_MODE_BURST_CAPTURE) {
        timer_prepare_burst_capture(if_pwm);
    }

    task_memory_read(pulses, widths, count * sizeof(*widths));
    /* The line stays idle after the burst */
    for (i = count; i < if_pwm->pulses_count; i++) {
        pulses[i] = 0;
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

static int timer_receive(
    if_pwm_t *iface,
    uint32_t *widths,
    uint16_t count)
{
    timer_if_t *if_pwm = (timer_if_t *) iface;
    uint32_t *edges = if_pwm->pulses;
    uint32_t period_ticks;
    int widths_count;
    int i;

    if (edges == NULL || if_pwm->mode != PWM_MODE_BURST_CAPTURE || timer_is_sending(if_pwm)) {
        return -1;
    }

    rtos_critical_enter();
    widths_count = timer_stop_capture(if_pwm) - 1;
    rtos_critical_exit();
    if (widths_count > count) {
        widths_count = count;
    }
    if (widths_count <= 0) {
        return 0;
    }
    /* The count is read before the edges */
    __DMB();

    period_ticks = if_pwm->timer->clkdiv.period_ticks * TIMER_CAPTURE_PULSES;
    /* In place: the capture has ended, and its edges are taken. Each width replaces the edge before it */
    for (i = 0; i < widths_count; i++) {
        /* The counter wraps once at most between two edges that are closer than its period */
        edges[i] = edges[i + 1] - edges[i] + (edges[i + 1] < edges[i] ? period_ticks : 0);
    }
    task_memory_write(widths, edges, widths_count * sizeof(*widths));
    return widths_count;
}

/* The pin leaves the timer at once: the preload register does not delay it, and neither the DMA nor the other channels
 * need a change */
static void timer_hold_low(
    if_pwm_t *iface)
{
    GPIO_TypeDef *port;
    uint16_t mask;

    if (gpio_get_pin(&iface->header.rscs[TIMER_ARG_PIN], &port, &mask)) {
        /* The level before the output, so the pin has no pulse */
        gpio_set_value(port, mask, false);
        gpio_configure_out(port, mask);
    }
}

/* The transfer of a burst with capture is complete: its last pulse is over. Also called at the end of a capture that
 * fills the buffer. */
static void timer_burst_end_cb(
    const dma_stream_def_t *def,
    void *storage)
{
    timer_if_t *if_pwm = storage;
    timer_t *timer = if_pwm->timer;

    if (if_pwm->u.capture.line != TIMER_LINE_SENDING) {
        return;
    }
    CLEAR_BIT(timer->reg->DIER, timer_dma_request_bit(if_pwm));
    /* Each line is released at the end of its own burst: the ESC does not wait for the other channels */
    timer_release_line(if_pwm);
    if_pwm->u.capture.line = TIMER_LINE_RELEASED;
    timer->u.capture.sending--;
    if (timer->u.capture.sending == 0) {
        timer_start_capture(timer);
    }
}

FAST_CODE static void timer_irqhandler(
    timer_t *timer)
{
    int i;

    /* Two timers share an interrupt, and one of them may not be set up */
    if (timer->reg == NULL || timer->use != TIMER_USE_OUTPUT || !LL_TIM_IsActiveFlag_UPDATE(timer->reg)) {
        return;
    }
    LL_TIM_ClearFlag_UPDATE(timer->reg);
    for (i = 0; i < TIMER_CHANNELS; i++) {
        const timer_if_t *if_pwm = timer->u.output.ticks[i];

        if (if_pwm != NULL) {
            sc_trigger_from_isr(&if_pwm->u.tick);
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
