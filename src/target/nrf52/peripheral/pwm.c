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
#include "core/config.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "lib/clkdiv.h"
#include "target/nrf52/peripheral/pwm.h"
#include "target/nrf52/resource/gpio.h"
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
#define PWM_MAX_DIVIDER   128

/* The range of COUNTERTOP (6.17.5.15, page 272) */
#define PWM_MIN_COUNTERTOP 3
#define PWM_MAX_COUNTERTOP 32767

/*
 * The polarity bit of a compare value: the period starts high and falls at the compare value. The line stays low at 0,
 * and high from COUNTERTOP on (6.17.1, pages 255 and 256)
 */
#define PWM_FALLING_EDGE 0x8000

typedef struct pwm_unit_s pwm_unit_t;

/* Shared by the channels of a unit: the first configure sets the rate */
struct pwm_unit_s {
    /*
     * Sequence 0, one period long: a compare value per channel. The EasyDMA reads it between SEQSTART and SEQSTARTED,
     * at a time that the specification leaves open. So only the interrupt handler writes it, after SEQSTARTED and
     * before the next SEQSTART.
     */
    uint16_t compare[PWM_NUM_CHANNELS];

    /* Wanted periods per second, 0 until the unit runs */
    uint32_t frequency_hz;
    clkdiv_t clkdiv;

    /* NULL until configured */
    pwm_if_t *channels[PWM_NUM_CHANNELS];
};

/* In .bss: the EasyDMA reads RAM only */
static pwm_unit_t pwm_units[PERIPHERAL_INDEX_PWM_UNITS];

static int pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config);

static uint32_t pwm_get_period_ticks(const if_pwm_t *iface);

static float pwm_get_period_sec(const if_pwm_t *iface);

static void pwm_set_width(
    if_pwm_t *iface,
    uint32_t width);

static int pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count);

static void pwm_hold_low(if_pwm_t *iface);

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
    if_pwm->header.get_period_sec = pwm_get_period_sec;
    if_pwm->header.set_width = pwm_set_width;
    if_pwm->header.send = pwm_send;
    if_pwm->header.hold_low = pwm_hold_low;
    return 0;
}

/**
 * Finds the closest rate of a unit: the smallest divider whose period fits. Each period of a larger divider is also one of
 * a smaller divider, so none is closer
 *
 * @return false if the hardware does not have the rate with that many ticks
 */
static bool pwm_find_rate(
    uint32_t frequency_hz,
    uint32_t period_ticks_min,
    clkdiv_t *clkdiv)
{
    uint32_t divider;

    for (divider = 1; divider <= PWM_MAX_DIVIDER; divider *= 2) {
        const clkdiv_range_t range = {
            .divider_min = divider,
            .divider_max = divider,
            .period_ticks_min = period_ticks_min > PWM_MIN_COUNTERTOP ? period_ticks_min : PWM_MIN_COUNTERTOP,
            .period_ticks_max = PWM_MAX_COUNTERTOP,
        };
        if (clkdiv_find(PWM_BASE_CLOCK_HZ, frequency_hz, &range, clkdiv)) {
            return true;
        }
    }
    return false;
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
    pwm_unit_t *unit)
{
    NRF_PWM_Type *reg = def->reg;
    uint32_t i;

    for (i = 0; i < PWM_NUM_CHANNELS; i++) {
        unit->compare[i] = PWM_FALLING_EDGE;
    }

    /* The register holds the power of 2 */
    reg->PRESCALER = __builtin_ctz(unit->clkdiv.divider);
    reg->COUNTERTOP = unit->clkdiv.period_ticks;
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

/**
 * @param trigger of PWM_MODE_TICK, or NULL for PWM_MODE_CYCLIC
 */
static int pwm_configure_period(
    pwm_if_t *if_pwm,
    uint32_t frequency_hz,
    uint32_t period_ticks_min,
    const sc_trigger_t *trigger)
{
    const pwm_def_t *def = pwm_get_def(if_pwm);
    pwm_unit_t *unit = &pwm_units[def->unit];
    pwm_if_t **slot = &unit->channels[def->channel];
    bool starts = unit->frequency_hz == 0;
    clkdiv_t clkdiv;
    uint64_t rate_centihz;
    NRF_GPIO_Type *port;
    uint32_t mask;
    bool has_pin = gpio_get_pin(pwm_get_pin(if_pwm), &port, &mask);

    if (!pwm_find_rate(frequency_hz, period_ticks_min, &clkdiv)) {
        cf_error("No rate %lu on pwm%u", (unsigned long) frequency_hz, (unsigned) def->unit);
        return -1;
    }
    if (!starts && unit->frequency_hz != frequency_hz) {
        cf_error("Other rate on pwm%u", (unsigned) def->unit);
        return -1;
    }
    /* Without a pin, no resource keeps a second `per` line from the same channel */
    if (*slot != NULL && *slot != if_pwm) {
        log_synced_println("[pwm error]: Channel busy");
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
    if (trigger != NULL) {
        if_pwm->mode = PWM_MODE_TICK;
        if_pwm->u.tick = *trigger;
    } else {
        if_pwm->mode = PWM_MODE_CYCLIC;
        if_pwm->u.width = 0;
    }
    if (*slot == NULL) {
        *slot = if_pwm;
        if (starts) {
            unit->frequency_hz = frequency_hz;
            unit->clkdiv = clkdiv;
            pwm_start_unit(def, unit);
        } else if (has_pin) {
            /* Requests a stop at the end of a period, in which pwm_irqhandler() connects the pin */
            def->reg->INTENSET = PWM_INTENSET_STOPPED_Msk;
        }
    }
    rtos_critical_exit();

    if (starts) {
        rate_centihz = clkdiv_rate_centihz(PWM_BASE_CLOCK_HZ, &clkdiv);
        log_synced_println(
            "[pwm]: pwm%u rate %lu.%02lu Hz, wanted %lu",
            (unsigned) def->unit,
            (unsigned long) (rate_centihz / 100),
            (unsigned long) (rate_centihz % 100),
            (unsigned long) frequency_hz);
    }
    return 0;
}

int pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    switch (config->mode) {
    case PWM_MODE_CYCLIC:
        return pwm_configure_period(
            (pwm_if_t *) iface, config->u.cyclic.frequency_hz, config->u.cyclic.period_ticks_min, NULL);

    case PWM_MODE_TICK:
        return pwm_configure_period(
            (pwm_if_t *) iface, config->u.tick.frequency_hz, config->u.tick.period_ticks_min, &config->u.tick.trigger);

    case PWM_MODE_BURST:
    case PWM_MODE_BURST_CAPTURE:
        log_synced_println("[pwm error]: No bursts");
        return -1;
    }
    return -1;
}

uint32_t pwm_get_period_ticks(
    const if_pwm_t *iface)
{
    return pwm_units[pwm_get_def((const pwm_if_t *) iface)->unit].clkdiv.period_ticks;
}

float pwm_get_period_sec(
    const if_pwm_t *iface)
{
    return clkdiv_period_sec(PWM_BASE_CLOCK_HZ, &pwm_units[pwm_get_def((const pwm_if_t *) iface)->unit].clkdiv);
}

/* The interrupt copies the width to compare[], which only it writes */
void pwm_set_width(
    if_pwm_t *iface,
    uint32_t width)
{
    uint32_t period_ticks = pwm_get_period_ticks(iface);

    /* The compare value has 15 bits, a width 32 */
    ((pwm_if_t *) iface)->u.width = width < period_ticks ? width : period_ticks;
}

int pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    /* No PWM_MODE_BURST */
    return -1;
}

/*
 * A pin that is not connected has the level of the GPIO, and PSEL is written only while the unit is disabled. A STOP
 * would first take up to a whole period, so the unit is disabled at once: the other channels start their period over.
 */
void pwm_hold_low(
    if_pwm_t *iface)
{
    pwm_if_t *if_pwm = (pwm_if_t *) iface;
    const pwm_def_t *def = pwm_get_def(if_pwm);
    pwm_unit_t *unit = &pwm_units[def->unit];
    NRF_GPIO_Type *port;
    uint32_t mask;

    if (!gpio_get_pin(pwm_get_pin(if_pwm), &port, &mask)) {
        return;
    }
    /* High if the unit has stopped with a constant high */
    gpio_set_value(port, mask, false);
    /* pwm_enable() leaves the pin of an empty slot alone */
    unit->channels[def->channel] = NULL;
    def->reg->ENABLE = PWM_ENABLE_ENABLE_Disabled << PWM_ENABLE_ENABLE_Pos;
    def->reg->PSEL.OUT[def->channel] = PWM_PSEL_OUT_CONNECT_Disconnected << PWM_PSEL_OUT_CONNECT_Pos;
    pwm_enable(def->reg, unit);
    pwm_start_sequence(def->reg);
}

/* The compare value of a tick stays that of pwm_start_unit(), a low line */
static inline void pwm_update_channels(
    pwm_unit_t *unit)
{
    uint32_t i;
    for (i = 0; i < PWM_NUM_CHANNELS; i++) {
        const pwm_if_t *if_pwm = unit->channels[i];

        if (if_pwm == NULL) {
            continue;
        }
        if (if_pwm->mode == PWM_MODE_TICK) {
            sc_trigger_from_isr(&if_pwm->u.tick);
        } else {
            unit->compare[i] = PWM_FALLING_EDGE | if_pwm->u.width;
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
            gpio_set_value(port, mask, unit->compare[i] == (PWM_FALLING_EDGE | unit->clkdiv.period_ticks));
        }
    }
}

/*
 * SEQSTARTED comes at the start of each period, as each period has its own SEQSTART. The widths that the handler copies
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
        pwm_update_channels(unit);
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
