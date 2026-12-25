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

#include <stdint.h>
#include "stm32.h"

#include "core/interface_types.h"
#include "platform/stm32/peripheral/gpio_md.h"
#include "platform/stm32/resource/gpio.h"

typedef struct gpio_def_s gpio_def_t;
typedef struct gpio_if_s gpio_if_t;

/* Defined here, not in gpio.c: the generated gpio_md.c takes its size */
struct gpio_if_s {
    if_gpio_t header;
    /* The pin, resolved by gpio_init() from its resource, as gpio_configure_out() of resource/gpio.h takes it */
    GPIO_TypeDef *port;
    uint16_t mask;
};
