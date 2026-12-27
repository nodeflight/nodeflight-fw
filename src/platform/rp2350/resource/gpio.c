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

#include "platform/rp2350/resource/gpio.h"
#include "core/resource.h"

#include "hardware/resets.h"

#define GPIO_FUNC_SIO IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_SIO_0

_Static_assert(
    SIO_GPIO_HI_OUT_SET_OFFSET == SIO_GPIO_OUT_SET_OFFSET + 4 &&
        SIO_GPIO_HI_OUT_CLR_OFFSET == SIO_GPIO_OUT_CLR_OFFSET + 4 && SIO_GPIO_HI_IN_OFFSET == SIO_GPIO_IN_OFFSET + 4 &&
        SIO_GPIO_HI_OE_SET_OFFSET == SIO_GPIO_OE_SET_OFFSET + 4 &&
        SIO_GPIO_HI_OE_CLR_OFFSET == SIO_GPIO_OE_CLR_OFFSET + 4,
    "Registers of GPIO 32 to 47 not after those of GPIO 0 to 31");

void gpio_unreset(
    void)
{
    unreset_block_mask_wait_blocking(RESETS_RESET_IO_BANK0_BITS | RESETS_RESET_PADS_BANK0_BITS);
}

bool gpio_get_pin(
    const if_rs_t *rs,
    uint8_t *pin)
{
    uint8_t unit;
    uint16_t member;
    if (!if_rs_get_place(rs, &unit, &member)) {
        return false;
    }
    *pin = member;
    return true;
}

/*
 * Sets up the pad and its function. ISO holds the outputs of the pad at their present state until both are set up
 * (9.7, page 544); it is set after a reset, and a pin in use passes from one function to the next in one step.
 *
 * The input stays enabled, for gpio_get_value() and the edge interrupts. Drive strength, slew rate and Schmitt trigger
 * keep their reset values, 4 mA, slow and on (pages 705-706), which the SDK uses too.
 *
 * On revision A2, a pin between VIL and VIH with its input enabled sources about 120 uA, which the pull-down does not
 * overcome: a pin that was high stays at about 2.2 V (RP2350-E9, pages 1358-1359, fixed in A3). GPIO_PAD_PULL_DOWN
 * then needs an external pull-down of 8.2 kOhm or less. The workaround without it enables the input for each read
 * only, which rules out edge interrupts and the inputs of the peripherals. The pull-up is not affected.
 */
static void gpio_configure_pad(
    uint8_t pin,
    uint32_t pull,
    uint32_t ctrl)
{
    gpio_unreset();

    pads_bank0_hw->io[pin] = PADS_BANK0_GPIO0_ISO_BITS | PADS_BANK0_GPIO0_IE_BITS | PADS_BANK0_GPIO0_SCHMITT_BITS |
                             (PADS_BANK0_GPIO0_DRIVE_VALUE_4MA << PADS_BANK0_GPIO0_DRIVE_LSB) | pull;
    io_bank0_hw->io[pin].ctrl = ctrl;
    hw_clear_bits(&pads_bank0_hw->io[pin], PADS_BANK0_GPIO0_ISO_BITS);
}

void gpio_configure_alternative(
    const if_rs_t *rs,
    uint32_t pull,
    uint32_t invert)
{
    uint8_t pin;
    if (!gpio_get_pin(rs, &pin)) {
        return;
    }
    gpio_configure_pad(pin, pull, (uint32_t) rs->opt->attr << IO_BANK0_GPIO0_CTRL_FUNCSEL_LSB | invert);
}

/* Sets the direction of a pin with the SIO function */
static void gpio_set_direction(
    uint8_t pin,
    bool out)
{
    volatile uint32_t *reg = (volatile uint32_t *) (SIO_BASE + (out ? SIO_GPIO_OE_SET_OFFSET : SIO_GPIO_OE_CLR_OFFSET));
    reg[pin / 32] = UINT32_C(1) << (pin % 32);
}

void gpio_configure_out(
    uint8_t pin)
{
    gpio_set_direction(pin, true);
    gpio_configure_pad(pin, GPIO_PAD_PULL_NONE, GPIO_FUNC_SIO << IO_BANK0_GPIO0_CTRL_FUNCSEL_LSB);
}

void gpio_configure_in(
    uint8_t pin,
    uint32_t pull)
{
    gpio_set_direction(pin, false);
    gpio_configure_pad(pin, pull, GPIO_FUNC_SIO << IO_BANK0_GPIO0_CTRL_FUNCSEL_LSB);
}
