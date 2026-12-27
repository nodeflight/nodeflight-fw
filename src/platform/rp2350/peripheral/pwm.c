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
#include "platform/rp2350/peripheral/pwm.h"
#include "platform/rp2350/resource/gpio.h"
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

/* TOP + 1 of the 16-bit counter */
#define PWM_PERIOD_MAX UINT32_C(0x10000)

static int pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config);

static uint32_t pwm_get_period_ticks(
    const if_pwm_t *iface);

static int pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths);

/* The configured channels of each slice. The interrupt handler reads it, NULL for a channel not in use */
static pwm_if_t *volatile pwm_channels[PERIPHERAL_INDEX_PWM_UNITS][PWM_CHANNELS] = {0};

int pwm_init(
    if_header_t *iface)
{
    pwm_if_t *pwm = (pwm_if_t *) iface;

    pwm->header.configure = pwm_configure;
    pwm->header.get_period_ticks = pwm_get_period_ticks;
    pwm->header.send = pwm_send;
    pwm->def = *((const pwm_def_t *) pwm->header.header.peripheral->storage);

    /* All slices are one block. platform_init() has reset it, so the first instance only releases it */
    unreset_block_mask_wait_blocking(RESETS_RESET_PWM_BITS);
    return 0;
}

/**
 * Finds the value of DIV for the count rate closest to clock_hz, within 1/32 of a cycle of clk_sys per count
 *
 * @return false if the rate is out of range
 */
static bool pwm_calc_divider(
    uint32_t clock_hz,
    uint32_t *div)
{
    uint32_t div16;

    if (clock_hz == 0 || clock_hz > SystemCoreClock) {
        return false;
    }
    div16 = (SystemCoreClock * PWM_DIV16_MIN + clock_hz / 2) / clock_hz;
    if (div16 > PWM_DIV16_MAX) {
        return false;
    }
    /* INT is 0 for 256 (page 980), which the mask gives */
    *div = div16 & (PWM_CH0_DIV_INT_BITS | PWM_CH0_DIV_FRAC_BITS);
    return true;
}

int pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    pwm_if_t *pwm = (pwm_if_t *) iface;
    if_rs_t *rscs = pwm->header.header.rscs;
    pwm_slice_hw_t *reg = &pwm_hw->slice[pwm->def.slice];
    pwm_if_t *volatile *channel = &pwm_channels[pwm->def.slice][pwm->def.channel];
    uint32_t div;
    uint32_t top;

    switch (config->mode) {
    case PWM_MODE_CYCLIC:
        break;

    case PWM_MODE_BURST:
    case PWM_MODE_BURST_CAPTURE:
        cf_error("No bursts");
        return -1;
    }
    if (config->u.cyclic.pulses_count != 1) {
        cf_error("Only one pulse per update");
        return -1;
    }
    if (!pwm_calc_divider(config->u.cyclic.clock_hz, &div)) {
        cf_error("Clock rate out of range");
        return -1;
    }
    if (config->u.cyclic.period_ticks == 0 || config->u.cyclic.period_ticks > PWM_PERIOD_MAX) {
        cf_error("Period out of range");
        return -1;
    }
    top = config->u.cyclic.period_ticks - 1;

    /*
     * The channels of a slice share its counter: the first configure sets it up, a later one needs the same divider and
     * period. CC is 0 after the reset, a low output (12.5.2.2, page 977)
     */
    if (!(reg->csr & PWM_CH0_CSR_EN_BITS)) {
        reg->div = div;
        reg->top = top;
        reg->csr = PWM_CH0_CSR_EN_BITS;
    } else if (reg->div != div || reg->top != top) {
        cf_error("Clock or period differs in slice");
        return -1;
    }

    /* The interrupt leaves the channel alone while its callback changes */
    *channel = NULL;
    rtos_compiler_barrier();
    pwm->update_values_cb = config->u.cyclic.update_values_cb;
    pwm->storage = config->u.cyclic.storage;
    /* CC holds both channels. The XOR alias changes this one only, whatever the interrupt writes to the other */
    hw_write_masked(&reg->cc, 0, pwm->def.channel != 0 ? PWM_CH0_CC_B_BITS : PWM_CH0_CC_A_BITS);
    rtos_compiler_barrier();
    *channel = pwm;

    if (!if_rs_is_none(&rscs[PWM_ARG_PIN])) {
        gpio_configure_alternative(&rscs[PWM_ARG_PIN], GPIO_PAD_PULL_NONE, 0);
    }

    hw_set_bits(&pwm_hw->inte, UINT32_C(1) << pwm->def.slice);
    NVIC_SetPriority(PWM_IRQ_WRAP_0_IRQn, PWM_IRQ_PRIORITY);
    NVIC_EnableIRQ(PWM_IRQ_WRAP_0_IRQn);

    return 0;
}

static uint32_t pwm_get_period_ticks(
    const if_pwm_t *iface)
{
    return pwm_hw->slice[((const pwm_if_t *) iface)->def.slice].top + 1;
}

/* configure() takes neither PWM_MODE_BURST nor PWM_MODE_BURST_CAPTURE, so there is no burst to send */
static int pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths)
{
    (void) iface;
    (void) widths;
    return -1;
}

/*
 * Loads the pulse widths of the next cycle: the slice takes CC over as its counter wraps (12.5.2.3, page 978). Both
 * channels go in one write, since a 16-bit write to a register reaches both halves (2.1.5, page 24)
 */
static inline void pwm_update_slice(
    uint32_t slice)
{
    pwm_slice_hw_t *reg = &pwm_hw->slice[slice];
    uint32_t cc = reg->cc;
    uint32_t i;

    for (i = 0; i < PWM_CHANNELS; i++) {
        pwm_if_t *pwm = pwm_channels[slice][i];
        if (pwm != NULL) {
            uint32_t value;
            pwm->update_values_cb(&value, pwm->storage);
            /* A width of the period or more is a constant high, except at PWM_PERIOD_MAX, which CC cannot hold */
            if (value > UINT16_MAX) {
                value = UINT16_MAX;
            }
            cc = (cc & ~(UINT32_C(0xffff) << (16 * i))) | (value << (16 * i));
        }
    }
    reg->cc = cc;
}

/* The flags are cleared first, so a wrap during the callbacks raises the interrupt again (12.5.2.7, page 980) */
void PWM_IRQ_WRAP_0_Handler(
    void)
{
    uint32_t pending = pwm_hw->ints;
    pwm_hw->intr = pending;

    while (pending != 0) {
        pwm_update_slice(__builtin_ctz(pending));
        pending &= pending - 1;
    }
}
