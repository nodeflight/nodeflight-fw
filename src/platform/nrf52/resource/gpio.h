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

#include "nrf.h"

/*
 * A pin is the register block of its port and the mask of the pin in it: P0 has 32 pins, P1 has 16.
 * pull: GPIO_PIN_CNF_PULL_Disabled, GPIO_PIN_CNF_PULL_Pullup or GPIO_PIN_CNF_PULL_Pulldown
 */

/**
 * Gets the port and the pin mask of the pin of a slot
 *
 * @return false for pin_none
 */
bool gpio_get_pin(
    const if_rs_t *rs,
    NRF_GPIO_Type **port,
    uint32_t *mask);

/**
 * Gets the pin of a slot, not pin_none, as the PSEL registers of the peripherals take it: the pin in bits 0 to 4, the
 * port in bit 5
 */
uint32_t gpio_get_psel(const if_rs_t *rs);

/**
 * Makes a pin an output with the level of the last gpio_set_value(), low after a reset
 */
void gpio_configure_out(
    NRF_GPIO_Type *port,
    uint32_t mask);

void gpio_configure_in(
    NRF_GPIO_Type *port,
    uint32_t mask,
    uint32_t pull);

void gpio_set_value(
    NRF_GPIO_Type *port,
    uint32_t mask,
    bool value);

bool gpio_get_value(
    const NRF_GPIO_Type *port,
    uint32_t mask);
