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

#include "platform/nrf52/resource/gpio.h"

#include "nrf.h"

/* All pages are of the nRF52840 Product Specification v1.7 */

/* The unit of a pin is its port */
static NRF_GPIO_Type *const gpio_ports[] = {NRF_P0, NRF_P1};

bool gpio_get_pin(
    const if_rs_t *rs,
    NRF_GPIO_Type **port,
    uint32_t *mask)
{
    uint8_t unit;
    uint16_t member;
    if (!if_rs_get_place(rs, &unit, &member)) {
        return false;
    }
    *port = gpio_ports[unit];
    *mask = 1UL << member;
    return true;
}

uint32_t gpio_get_psel(
    const if_rs_t *rs)
{
    uint8_t unit = 0;
    uint16_t member = 0;
    if_rs_get_place(rs, &unit, &member);
    /* All PSEL registers have the fields of PSEL.TXD (6.34.9.24, page 529) */
    return ((uint32_t) unit << UARTE_PSEL_TXD_PORT_Pos) | ((uint32_t) member << UARTE_PSEL_TXD_PIN_Pos);
}

/* A single write changes direction, pull and input buffer at once, so the pin has no state in between */
void gpio_configure_out(
    NRF_GPIO_Type *port,
    uint32_t mask)
{
    /* The input buffer stays connected: IN does not follow the pin without it */
    port->PIN_CNF[__builtin_ctz(mask)] = (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos) |
                                         (GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
                                         (GPIO_PIN_CNF_PULL_Disabled << GPIO_PIN_CNF_PULL_Pos) |
                                         (GPIO_PIN_CNF_DRIVE_S0S1 << GPIO_PIN_CNF_DRIVE_Pos) |
                                         (GPIO_PIN_CNF_SENSE_Disabled << GPIO_PIN_CNF_SENSE_Pos);
}

void gpio_configure_in(
    NRF_GPIO_Type *port,
    uint32_t mask,
    uint32_t pull)
{
    port->PIN_CNF[__builtin_ctz(mask)] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
                                         (GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
                                         (pull << GPIO_PIN_CNF_PULL_Pos) |
                                         (GPIO_PIN_CNF_SENSE_Disabled << GPIO_PIN_CNF_SENSE_Pos);
}

void gpio_set_value(
    NRF_GPIO_Type *port,
    uint32_t mask,
    bool value)
{
    if (value) {
        port->OUTSET = mask;
    } else {
        port->OUTCLR = mask;
    }
}

bool gpio_get_value(
    const NRF_GPIO_Type *port,
    uint32_t mask)
{
    return 0 != (port->IN & mask);
}
