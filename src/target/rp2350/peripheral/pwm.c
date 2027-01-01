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
#include "target/rp2350/peripheral/pwm.h"
#include "target/rp2350/resource/gpio.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include "RP2350.h"
#include "hardware/resets.h"
#include "hardware/structs/pwm.h"

#include <stdbool.h>
#include <stddef.h>

/* All pages are of the RP2350 datasheet, edition 2026-11-19 */

#define PWM_IRQ_PRIORITY 9

/* Channels of a slice, A and B */
#define PWM_CHANNELS 2

/* The divider in 1/16: 8 bits of integer, 4 of fraction, 1 to 256 (12.5.2.4, page 978; 12.5.2.6, page 980) */
#define PWM_DIV16_MIN UINT32_C(16)
#define PWM_DIV16_MAX UINT32_C(4096)

/* TOP + 1 of the 16-bit counter. One less than it has, so CC can hold a width of the whole period, a constant high */
#define PWM_PERIOD_MAX UINT32_C(0xffff)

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

typedef struct pwm_slice_s {
    /* Wanted periods per second, 0 until the slice runs */
    uint32_t frequency_hz;
    /* The channels in PWM_MODE_TICK, read by the interrupt */
    pwm_if_t *volatile ticks[PWM_CHANNELS];
} pwm_slice_t;

static pwm_slice_t pwm_slices[PERIPHERAL_INDEX_PWM_UNITS];

int pwm_init(
    if_header_t *iface)
{
    pwm_if_t *pwm = (pwm_if_t *) iface;

    pwm->header.configure = pwm_configure;
    pwm->header.get_period_ticks = pwm_get_period_ticks;
    pwm->header.get_period_sec = pwm_get_period_sec;
    pwm->header.set_width = pwm_set_width;
    pwm->header.send = pwm_send;
    pwm->header.hold_low = pwm_hold_low;
    pwm->def = *((const pwm_def_t *) pwm->header.header.peripheral->storage);

    /* All slices are one block. platform_init() has reset it, so the first instance only releases it */
    unreset_block_mask_wait_blocking(RESETS_RESET_PWM_BITS);
    return 0;
}

int pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    pwm_if_t *pwm = (pwm_if_t *) iface;
    if_rs_t *rscs = pwm->header.header.rscs;
    pwm_slice_hw_t *reg = &pwm_hw->slice[pwm->def.slice];
    pwm_slice_t *slice = &pwm_slices[pwm->def.slice];
    pwm_if_t *volatile *tick = &slice->ticks[pwm->def.channel];
    uint32_t frequency_hz;
    uint32_t period_ticks_min;
    /* The divider is in 1/16, so the clock is too */
    uint32_t clock_hz = SystemCoreClock * PWM_DIV16_MIN;
    clkdiv_t clkdiv;
    uint64_t rate_centihz;

    switch (config->mode) {
    case PWM_MODE_CYCLIC:
        frequency_hz = config->u.cyclic.frequency_hz;
        period_ticks_min = config->u.cyclic.period_ticks_min;
        break;

    case PWM_MODE_TICK:
        frequency_hz = config->u.tick.frequency_hz;
        period_ticks_min = config->u.tick.period_ticks_min;
        break;

    case PWM_MODE_BURST:
    case PWM_MODE_BURST_CAPTURE:
    default:
        cf_error("No bursts");
        return -1;
    }
    if (slice->frequency_hz == 0) {
        const clkdiv_range_t range = {
            .divider_min = PWM_DIV16_MIN,
            .divider_max = PWM_DIV16_MAX,
            .period_ticks_min = period_ticks_min,
            .period_ticks_max = PWM_PERIOD_MAX,
        };
        if (!clkdiv_find(clock_hz, frequency_hz, &range, &clkdiv)) {
            cf_error("No rate %lu on pwm%u", (unsigned long) frequency_hz, (unsigned) pwm->def.slice);
            return -1;
        }
    } else if (slice->frequency_hz != frequency_hz || pwm_get_period_ticks(iface) < period_ticks_min) {
        cf_error("Other rate on pwm%u", (unsigned) pwm->def.slice);
        return -1;
    }

    /*
     * The channels of a slice share its counter: the first configure sets it up, a later one needs the same rate.
     * CC is 0 after the reset, a low output (12.5.2.2, page 977)
     */
    if (slice->frequency_hz == 0) {
        slice->frequency_hz = frequency_hz;
        /* INT is 0 for 256 (page 980), which the mask gives */
        reg->div = clkdiv.divider & (PWM_CH0_DIV_INT_BITS | PWM_CH0_DIV_FRAC_BITS);
        reg->top = clkdiv.period_ticks - 1;
        reg->csr = PWM_CH0_CSR_EN_BITS;

        rate_centihz = clkdiv_rate_centihz(clock_hz, &clkdiv);
        log_synced_println(
            "[pwm]: pwm%u rate %lu.%02lu Hz, wanted %lu",
            (unsigned) pwm->def.slice,
            (unsigned long) (rate_centihz / 100),
            (unsigned long) (rate_centihz % 100),
            (unsigned long) frequency_hz);
    }

    /* The interrupt leaves the channel alone while its event changes */
    *tick = NULL;
    pwm_set_width(iface, 0);

    if (!if_rs_is_none(&rscs[PWM_ARG_PIN])) {
        gpio_configure_alternative(&rscs[PWM_ARG_PIN], GPIO_PAD_PULL_NONE, 0);
    }

    if (config->mode == PWM_MODE_TICK) {
        rtos_compiler_barrier();
        pwm->tick = config->u.tick.trigger;
        rtos_compiler_barrier();
        *tick = pwm;

        hw_set_bits(&pwm_hw->inte, UINT32_C(1) << pwm->def.slice);
        NVIC_SetPriority(PWM_IRQ_WRAP_0_IRQn, PWM_IRQ_PRIORITY);
        NVIC_EnableIRQ(PWM_IRQ_WRAP_0_IRQn);
    }

    return 0;
}

static uint32_t pwm_get_period_ticks(
    const if_pwm_t *iface)
{
    return pwm_hw->slice[((const pwm_if_t *) iface)->def.slice].top + 1;
}

static float pwm_get_period_sec(
    const if_pwm_t *iface)
{
    uint32_t divider = pwm_hw->slice[((const pwm_if_t *) iface)->def.slice].div;

    return clkdiv_period_sec(
        SystemCoreClock * PWM_DIV16_MIN,
        &(const clkdiv_t) {
            /* configure() writes 0 for the largest */
            .divider = divider != 0 ? divider : PWM_DIV16_MAX,
            .period_ticks = pwm_get_period_ticks(iface),
        });
}

/*
 * The slice takes CC over as its counter wraps (12.5.2.3, page 978), so a running pulse keeps its width. CC holds both
 * channels: the XOR alias changes this one only, whatever another task writes to the other
 */
static void pwm_set_width(
    if_pwm_t *iface,
    uint32_t width)
{
    const pwm_def_t *def = &((const pwm_if_t *) iface)->def;

    /* A width of the period or more is a constant high */
    if (width > UINT16_MAX) {
        width = UINT16_MAX;
    }
    if (def->channel != 0) {
        hw_write_masked(&pwm_hw->slice[def->slice].cc, width << PWM_CH0_CC_B_LSB, PWM_CH0_CC_B_BITS);
    } else {
        hw_write_masked(&pwm_hw->slice[def->slice].cc, width << PWM_CH0_CC_A_LSB, PWM_CH0_CC_A_BITS);
    }
}

/* configure() takes neither PWM_MODE_BURST nor PWM_MODE_BURST_CAPTURE, so there is no burst to send */
static int pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    (void) iface;
    (void) widths;
    (void) count;
    return -1;
}

/* The pin leaves the slice, so its other channel needs no change */
static void pwm_hold_low(
    if_pwm_t *iface)
{
    uint8_t pin;

    if (gpio_get_pin(&iface->header.rscs[PWM_ARG_PIN], &pin)) {
        /* The level before the output, so the pin has no pulse */
        gpio_set_value(pin, false);
        gpio_configure_out(pin);
    }
}

static inline void pwm_notify_slice(
    const pwm_slice_t *slice)
{
    uint32_t i;

    for (i = 0; i < PWM_CHANNELS; i++) {
        const pwm_if_t *pwm = slice->ticks[i];

        if (pwm != NULL) {
            sc_trigger_from_isr(&pwm->tick);
        }
    }
}

/* The flags are cleared first, so a wrap during the notifications raises the interrupt again (12.5.2.7, page 980) */
void PWM_IRQ_WRAP_0_Handler(
    void)
{
    uint32_t pending = pwm_hw->ints;
    pwm_hw->intr = pending;

    while (pending != 0) {
        pwm_notify_slice(&pwm_slices[__builtin_ctz(pending)]);
        pending &= pending - 1;
    }
}
