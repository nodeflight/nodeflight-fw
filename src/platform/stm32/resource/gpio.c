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

#include "platform/stm32/resource/gpio.h"
#include "core/resource.h"

#include "stm32.h"

#include <stddef.h>

static GPIO_TypeDef *const gpio_ports[] = {
#ifdef GPIOA
    [0] = GPIOA,
#endif
#ifdef GPIOB
    [1] = GPIOB,
#endif
#ifdef GPIOC
    [2] = GPIOC,
#endif
#ifdef GPIOD
    [3] = GPIOD,
#endif
#ifdef GPIOE
    [4] = GPIOE,
#endif
#ifdef GPIOF
    [5] = GPIOF,
#endif
#ifdef GPIOG
    [6] = GPIOG,
#endif
#ifdef GPIOH
    [7] = GPIOH,
#endif
#ifdef GPIOI
    [8] = GPIOI,
#endif
#ifdef GPIOJ
    [9] = GPIOJ,
#endif
#ifdef GPIOK
    [10] = GPIOK,
#endif
};

bool gpio_get_pin(
    const if_rs_t *rs,
    GPIO_TypeDef **port,
    uint16_t *mask)
{
    uint8_t unit;
    uint16_t member;
    if (!if_rs_get_place(rs, &unit, &member)) {
        return false;
    }
    /* The unit of a pin is the position of its port in the family, port a 0 */
    *port = gpio_ports[unit];
    *mask = 1 << member;
    return true;
}

uint8_t gpio_port_index(
    const GPIO_TypeDef *port)
{
    uint8_t i;
    /* The port comes from gpio_get_pin(), so it is in the table */
    for (i = 0; gpio_ports[i] != port; i++) {
    }
    return i;
}

void gpio_configure_alternative(
    const if_rs_t *rs,
    uint32_t pull)
{
    GPIO_TypeDef *port;
    uint16_t mask;
    if (!gpio_get_pin(rs, &port, &mask)) {
        return;
    }
    LL_GPIO_Init(
        port,
        &(LL_GPIO_InitTypeDef) {
            .Pin = mask,
            .Mode = LL_GPIO_MODE_ALTERNATE,
            .Speed = LL_GPIO_SPEED_FREQ_VERY_HIGH,
            .OutputType = LL_GPIO_OUTPUT_PUSHPULL,
            .Pull = pull,
            .Alternate = rs->opt->attr & 0x0f,
        });
}

void gpio_configure_out(
    GPIO_TypeDef *port,
    uint16_t mask)
{
    LL_GPIO_Init(
        port,
        &(LL_GPIO_InitTypeDef) {
            .Pin = mask,
            .Mode = LL_GPIO_MODE_OUTPUT,
            .Speed = LL_GPIO_SPEED_FREQ_VERY_HIGH,
            .OutputType = LL_GPIO_OUTPUT_PUSHPULL,
            .Pull = LL_GPIO_PULL_NO,
            .Alternate = 0,
        });
}

void gpio_configure_in(
    GPIO_TypeDef *port,
    uint16_t mask,
    uint32_t pull)
{
    LL_GPIO_Init(
        port,
        &(LL_GPIO_InitTypeDef) {
            .Pin = mask,
            .Mode = LL_GPIO_MODE_INPUT,
            .Speed = LL_GPIO_SPEED_FREQ_VERY_HIGH,
            .OutputType = LL_GPIO_OUTPUT_PUSHPULL,
            .Pull = pull,
            .Alternate = 0,
        });
}

void gpio_set_value(
    GPIO_TypeDef *port,
    uint16_t mask,
    bool value)
{
    if (value) {
        LL_GPIO_SetOutputPin(port, mask);
    } else {
        LL_GPIO_ResetOutputPin(port, mask);
    }
}

bool gpio_get_value(
    GPIO_TypeDef *port,
    uint16_t mask)
{
    return 0 != (LL_GPIO_ReadInputPort(port) & mask);
}
