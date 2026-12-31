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

#include <stdbool.h>
#include <stdint.h>

#include "core/interface.h"

#include "RP2350.h"
#include "hardware/structs/io_bank0.h"
#include "hardware/structs/pads_bank0.h"

/*
 * All pages are of the RP2350 datasheet, edition 2026-11-19.
 *
 * A pin is the number of its GPIO, 0 to 47, the member of its resource.
 */

/* pull: one of */
#define GPIO_PAD_PULL_NONE 0
#define GPIO_PAD_PULL_UP   PADS_BANK0_GPIO0_PUE_BITS
#define GPIO_PAD_PULL_DOWN PADS_BANK0_GPIO0_PDE_BITS

/* invert: 0, or any of. The levels between the pad and the peripheral (GPIO0_CTRL, pages 553-554) */
#define GPIO_INVERT_IN  (IO_BANK0_GPIO0_CTRL_INOVER_VALUE_INVERT << IO_BANK0_GPIO0_CTRL_INOVER_LSB)
#define GPIO_INVERT_OUT (IO_BANK0_GPIO0_CTRL_OUTOVER_VALUE_INVERT << IO_BANK0_GPIO0_CTRL_OUTOVER_LSB)

/**
 * Takes the registers of the pins out of reset, except those of the SIO, which has none; any number of calls. The
 * gpio_configure functions include it
 */
void gpio_unreset(void);

/**
 * Gets the pin of a slot
 *
 * @return false for pin_none
 */
bool gpio_get_pin(
    const if_rs_t *rs,
    uint8_t *pin);

/**
 * Configures the pin of a slot for the function of its option; does nothing for pin_none
 */
void gpio_configure_alternative(
    const if_rs_t *rs,
    uint32_t pull,
    uint32_t invert);

/**
 * Configures the pin as output, at the level of the last gpio_set_value(), low after a reset of the chip
 */
void gpio_configure_out(uint8_t pin);

void gpio_configure_in(
    uint8_t pin,
    uint32_t pull);

/*
 * The SIO has two registers per function: GPIO 0 to 31 and, 4 bytes later, GPIO 32 to 47 (3.1.3, page 36). The set and
 * clear registers change one pin in one write, so tasks and interrupts need no lock.
 */
static inline void gpio_set_value(
    uint8_t pin,
    bool value)
{
    volatile uint32_t *reg = (volatile uint32_t *) (SIO_BASE +
                                                    (value ? SIO_GPIO_OUT_SET_OFFSET : SIO_GPIO_OUT_CLR_OFFSET));
    reg[pin / 32] = UINT32_C(1) << (pin % 32);
}

/* The level at the pad, whatever the function of the pin (9.8, page 545) */
static inline bool gpio_get_value(
    uint8_t pin)
{
    const volatile uint32_t *reg = (const volatile uint32_t *) (SIO_BASE + SIO_GPIO_IN_OFFSET);
    return ((reg[pin / 32] >> (pin % 32)) & 1) != 0;
}
