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

#include "core/peripheral.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "platform/nrf52/peripheral/pwm.h"
#include "platform/nrf52/resource/gpio.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include "nrf.h"

#include <stdbool.h>
#include <stddef.h>

/* All pages are of the nRF52840 Product Specification v1.7 */

/* Below the edge interrupts of gpio.c, above uart.c and USB, see FreeRTOSConfig.h */
#define PWM_IRQ_PRIORITY 4

#define PWM_NUM_CHANNELS 4

/* The clock before the prescaler, which divides it by 2^0 to 2^7 (6.17.5.16, page 272) */
#define PWM_BASE_CLOCK_HZ 16000000UL
#define PWM_MAX_PRESCALER PWM_PRESCALER_PRESCALER_DIV_128

/* The range of COUNTERTOP (6.17.5.15, page 272) */
#define PWM_MIN_COUNTERTOP 3
#define PWM_MAX_COUNTERTOP 32767

/*
 * The polarity bit of a compare value: the period starts high and falls at the compare value. The line stays low at 0,
 * and high from COUNTERTOP on (6.17.1, pages 255 and 256)
 */
#define PWM_FALLING_EDGE 0x8000

typedef struct pwm_unit_s pwm_unit_t;
typedef struct pwm_timing_s pwm_timing_t;

/* Shared by the channels of a unit: the first configure sets the clock and the period */
struct pwm_unit_s {
    /*
     * Sequence 0, one period long: a compare value per channel. The EasyDMA reads it between SEQSTART and SEQSTARTED,
     * at a time that the specification leaves open. So only the interrupt handler writes it, after SEQSTARTED and
     * before the next SEQSTART.
     */
    uint16_t compare[PWM_NUM_CHANNELS];

    /* 0 until the unit runs */
    uint32_t clock_hz;
    uint32_t period_ticks;

    /* NULL until configured */
    pwm_if_t *channels[PWM_NUM_CHANNELS];
};

/* The values of the registers PRESCALER and COUNTERTOP */
struct pwm_timing_s {
    uint32_t prescaler;
    uint32_t countertop;
};

/* In .bss: the EasyDMA reads RAM only */
static pwm_unit_t pwm_units[PERIPHERAL_INDEX_PWM_UNITS];

static int pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config);

static uint32_t pwm_get_period_ticks(const if_pwm_t *iface);

static int pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths);

static inline const pwm_def_t *pwm_get_def(
    const pwm_if_t *if_pwm)
{
    return if_pwm->header.header.peripheral->storage;
}

static inline const if_rs_t *pwm_get_pin(
    const pwm_if_t *if_pwm)
{
    return &if_pwm->header.header.rscs[PWM_ARG_PIN];
}

int pwm_init(
    if_header_t *iface)
{
    pwm_if_t *if_pwm = (pwm_if_t *) iface;

    if_pwm->header.configure = pwm_configure;
    if_pwm->header.get_period_ticks = pwm_get_period_ticks;
    if_pwm->header.send = pwm_send;
    return 0;
}

static inline bool pwm_is_countertop(
    uint32_t ticks)
{
    return ticks >= PWM_MIN_COUNTERTOP && ticks <= PWM_MAX_COUNTERTOP;
}

/**
 * Finds the registers for a clock and a period, without rounding
 *
 * An output needs the clock itself, the unit of its pulse widths. Without a pin, only the period has an effect, so
 * another clock serves that has the same period in whole ticks.
 *
 * @return false if the hardware does not have the clock or the period
 */
static bool pwm_get_timing(
    uint32_t clock_hz,
    uint32_t period_ticks,
    bool has_pin,
    pwm_timing_t *timing)
{
    uint32_t prescaler;
    uint64_t base_ticks;

    /* Also first choice without a pin: a channel with a pin can join the unit later */
    for (prescaler = 0; prescaler <= PWM_MAX_PRESCALER; prescaler++) {
        if ((PWM_BASE_CLOCK_HZ >> prescaler) == clock_hz && pwm_is_countertop(period_ticks)) {
            *timing = (pwm_timing_t) {.prescaler = prescaler, .countertop = period_ticks};
            return true;
        }
    }

    if (has_pin || clock_hz == 0) {
        return false;
    }

    base_ticks = (uint64_t) PWM_BASE_CLOCK_HZ * period_ticks;
    if (base_ticks % clock_hz != 0) {
        return false;
    }
    base_ticks /= clock_hz;
    for (prescaler = 0; prescaler < PWM_MAX_PRESCALER && base_ticks > PWM_MAX_COUNTERTOP; prescaler++) {
        if (base_ticks % 2 != 0) {
            return false;
        }
        base_ticks /= 2;
    }
    if (base_ticks > PWM_MAX_COUNTERTOP || base_ticks < PWM_MIN_COUNTERTOP) {
        return false;
    }
    *timing = (pwm_timing_t) {.prescaler = prescaler, .countertop = (uint32_t) base_ticks};
    return true;
}

/* Enables a stopped unit with the pins of all its channels: PSEL is written while the unit is disabled (table 75, page
 * 261) */
static void pwm_enable(
    NRF_PWM_Type *reg,
    const pwm_unit_t *unit)
{
    uint32_t i;

    reg->ENABLE = PWM_ENABLE_ENABLE_Disabled << PWM_ENABLE_ENABLE_Pos;
    for (i = 0; i < PWM_NUM_CHANNELS; i++) {
        const pwm_if_t *if_pwm = unit->channels[i];
        if (if_pwm != NULL && !if_rs_is_none(pwm_get_pin(if_pwm))) {
            /* CONNECT is 0 for connected */
            reg->PSEL.OUT[i] = gpio_get_psel(pwm_get_pin(if_pwm));
        }
    }
    reg->ENABLE = PWM_ENABLE_ENABLE_Enabled << PWM_ENABLE_ENABLE_Pos;
}

/* Hands compare[] to the EasyDMA. A unit that runs applies it at the next period, one that is stopped starts with it */
static inline void pwm_start_sequence(
    NRF_PWM_Type *reg)
{
    /* The values reach the memory before the EasyDMA reads them */
    __DSB();
    reg->TASKS_SEQSTART[0] = 1;
}

/* Starts a unit after its reset: counting up, without loops or shortcuts, so erratum 183 does not apply */
static void pwm_start_unit(
    const pwm_def_t *def,
    pwm_unit_t *unit,
    const pwm_timing_t *timing)
{
    NRF_PWM_Type *reg = def->reg;
    uint32_t i;

    for (i = 0; i < PWM_NUM_CHANNELS; i++) {
        unit->compare[i] = PWM_FALLING_EDGE;
    }

    reg->PRESCALER = timing->prescaler;
    reg->COUNTERTOP = timing->countertop;
    reg->DECODER = (PWM_DECODER_LOAD_Individual << PWM_DECODER_LOAD_Pos) |
                   (PWM_DECODER_MODE_RefreshCount << PWM_DECODER_MODE_Pos);
    reg->SEQ[0].PTR = (uint32_t) unit->compare;
    reg->SEQ[0].CNT = PWM_NUM_CHANNELS;
    /* 1 after a reset */
    reg->SEQ[0].REFRESH = 0;
    reg->INTENSET = PWM_INTENSET_SEQSTARTED0_Msk;

    NVIC_SetPriority(def->irqn, PWM_IRQ_PRIORITY);
    NVIC_EnableIRQ(def->irqn);

    pwm_enable(reg, unit);
    pwm_start_sequence(reg);
}

static int pwm_configure_cyclic(
    pwm_if_t *if_pwm,
    const if_pwm_cf_t *config)
{
    const pwm_def_t *def = pwm_get_def(if_pwm);
    pwm_unit_t *unit = &pwm_units[def->unit];
    pwm_if_t **slot = &unit->channels[def->channel];
    uint32_t clock_hz = config->u.cyclic.clock_hz;
    uint32_t period_ticks = config->u.cyclic.period_ticks;
    pwm_timing_t timing;
    NRF_GPIO_Type *port;
    uint32_t mask;
    bool has_pin = gpio_get_pin(pwm_get_pin(if_pwm), &port, &mask);

    /* The channels share one sequence, so its length is the same for all: longer buffers would have to match, also
     * those of channels that are configured later */
    if (config->u.cyclic.pulses_count != 1) {
        log_println("[pwm error]: Pulse count %u, not 1", (unsigned) config->u.cyclic.pulses_count);
        return -1;
    }
    if (!pwm_get_timing(clock_hz, period_ticks, has_pin, &timing)) {
        log_println(
            "[pwm error]: Invalid clock %lu Hz, period %lu", (unsigned long) clock_hz, (unsigned long) period_ticks);
        return -1;
    }
    if (unit->clock_hz != 0 && (unit->clock_hz != clock_hz || unit->period_ticks != period_ticks)) {
        log_println("[pwm error]: Clock or period differs in unit %u", (unsigned) def->unit);
        return -1;
    }
    /* Without a pin, no resource keeps a second `per` line from the same channel */
    if (*slot != NULL && *slot != if_pwm) {
        log_println("[pwm error]: Channel busy");
        return -1;
    }

    if (has_pin && *slot == NULL) {
        /* The GPIO holds the line low until the unit takes the pin over, and while the unit is stopped (6.17.4, pages
         * 265 and 266). The level before the output, so the pin has no pulse */
        gpio_set_value(port, mask, false);
        gpio_configure_out(port, mask);
    }

    /* Against the interrupt of the unit, which another channel may have started */
    rtos_critical_enter();
    if_pwm->update_values_cb = config->u.cyclic.update_values_cb;
    if_pwm->storage = config->u.cyclic.storage;
    if (*slot == NULL) {
        *slot = if_pwm;
        if (unit->clock_hz == 0) {
            unit->clock_hz = clock_hz;
            unit->period_ticks = period_ticks;
            pwm_start_unit(def, unit, &timing);
        } else if (has_pin) {
            /* Requests a stop at the end of a period, in which pwm_irqhandler() connects the pin */
            def->reg->INTENSET = PWM_INTENSET_STOPPED_Msk;
        }
    }
    rtos_critical_exit();
    return 0;
}

int pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    switch (config->mode) {
    case PWM_MODE_CYCLIC:
        return pwm_configure_cyclic((pwm_if_t *) iface, config);

    case PWM_MODE_BURST:
    case PWM_MODE_BURST_CAPTURE:
        log_println("[pwm error]: No bursts");
        return -1;
    }
    return -1;
}

uint32_t pwm_get_period_ticks(
    const if_pwm_t *iface)
{
    return pwm_units[pwm_get_def((const pwm_if_t *) iface)->unit].period_ticks;
}

int pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths)
{
    /* No PWM_MODE_BURST */
    return -1;
}

static inline void pwm_update_values(
    pwm_unit_t *unit)
{
    uint32_t i;
    for (i = 0; i < PWM_NUM_CHANNELS; i++) {
        const pwm_if_t *if_pwm = unit->channels[i];
        if (if_pwm != NULL) {
            uint32_t width = 0;
            if_pwm->update_values_cb(&width, if_pwm->storage);
            /* The compare value has 15 bits, a width 32 */
            if (width > unit->period_ticks) {
                width = unit->period_ticks;
            }
            unit->compare[i] = PWM_FALLING_EDGE | width;
        }
    }
}

/*
 * Sets the levels that the connected pins have while the unit is stopped, those of the GPIO: high for a line that is
 * constantly high in the period after the stop, so it gets no low pulse, and low for the others
 */
static void pwm_set_stop_levels(
    const NRF_PWM_Type *reg,
    const pwm_unit_t *unit)
{
    uint32_t i;
    for (i = 0; i < PWM_NUM_CHANNELS; i++) {
        NRF_GPIO_Type *port;
        uint32_t mask;
        /* A pin that waits for its connection stays low */
        if ((reg->PSEL.OUT[i] & PWM_PSEL_OUT_CONNECT_Msk) == 0 &&
            gpio_get_pin(pwm_get_pin(unit->channels[i]), &port, &mask)) {
            gpio_set_value(port, mask, unit->compare[i] == (PWM_FALLING_EDGE | unit->period_ticks));
        }
    }
}

/*
 * SEQSTARTED comes at the start of each period, as each period has its own SEQSTART. The widths that the callbacks give
 * in a period are those of the next one. If the handler is later than a whole period, the unit repeats the last widths.
 *
 * A pin is connected between two periods: the handler gives a STOP in place of the SEQSTART, the unit stops at the end
 * of the period, and the SEQSTART follows after STOPPED. No period is lost, the restart is late by the latency of the
 * interrupt. The interrupt of STOPPED is enabled only while a pin waits, and is the request for the stop.
 */
static inline void pwm_irqhandler(
    pwm_unit_t *unit,
    NRF_PWM_Type *reg)
{
    if (reg->EVENTS_SEQSTARTED[0] != 0) {
        reg->EVENTS_SEQSTARTED[0] = 0;
        pwm_update_values(unit);
        if ((reg->INTENSET & PWM_INTENSET_STOPPED_Msk) != 0) {
            pwm_set_stop_levels(reg, unit);
            reg->TASKS_STOP = 1;
        } else {
            pwm_start_sequence(reg);
        }
    }
    /* This read, and the one below, also lets the clear before it reach the NVIC (6.1.8, page 104) */
    if (reg->EVENTS_STOPPED != 0) {
        reg->EVENTS_STOPPED = 0;
        (void) reg->EVENTS_STOPPED;
        reg->INTENCLR = PWM_INTENCLR_STOPPED_Msk;
        pwm_enable(reg, unit);
        pwm_start_sequence(reg);
    }
}

void PWM0_IRQHandler(
    void)
{
    pwm_irqhandler(&pwm_units[0], NRF_PWM0);
}

void PWM1_IRQHandler(
    void)
{
    pwm_irqhandler(&pwm_units[1], NRF_PWM1);
}

void PWM2_IRQHandler(
    void)
{
    pwm_irqhandler(&pwm_units[2], NRF_PWM2);
}

void PWM3_IRQHandler(
    void)
{
    pwm_irqhandler(&pwm_units[3], NRF_PWM3);
}
