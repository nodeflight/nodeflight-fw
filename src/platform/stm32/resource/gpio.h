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

#include "core/resource.h"
#include "core/interface.h"

#include "stm32.h"

/*
 * A pin is the register block of its port and the mask of the pin in it: 16 pins per port, the width of the port
 * registers. pull: LL_GPIO_PULL_NO, LL_GPIO_PULL_UP or LL_GPIO_PULL_DOWN
 */

/**
 * Gets the port and the pin mask of the pin of a slot
 *
 * @return false for pin_none
 */
bool gpio_get_pin(
    const if_rs_t *rs,
    GPIO_TypeDef **port,
    uint16_t *mask);

/**
 * Gets the position of a port in the family, port a 0: the unit of its pins in the resources and the port number of
 * the SYSCFG EXTI source selection
 */
uint8_t gpio_port_index(
    const GPIO_TypeDef *port);

/**
 * Configures the pin of a slot for the alternate function of its option; does nothing for pin_none
 */
void gpio_configure_alternative(
    const if_rs_t *rs,
    uint32_t pull);

void gpio_configure_out(
    GPIO_TypeDef *port,
    uint16_t mask);

void gpio_configure_in(
    GPIO_TypeDef *port,
    uint16_t mask,
    uint32_t pull);

void gpio_set_value(
    GPIO_TypeDef *port,
    uint16_t mask,
    bool value);

bool gpio_get_value(
    GPIO_TypeDef *port,
    uint16_t mask);
