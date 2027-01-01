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

/*
 * A PPI channel leads from the edge event of the pin to a capture of TIMER4, the clock of systime.c in microseconds.
 * The delay is at most one cycle of 16 MHz (nRF52840 PS v1.7, 6.16, page 248).
 */

#include "target/driver_test/edge_time.h"

#include "target/nrf52/peripheral/gpio.h"
#include "target/nrf52/resource/gpio.h"

#include "nrf.h"

#include <stddef.h>

/* The firmware uses no PPI channel, and CC[0] and CC[1] of the timer, see systime.c */
#define EDGE_TIME_PPI_CHANNEL 0
#define EDGE_TIME_CC          2

#define EDGE_TIME_PIN_MASK (GPIOTE_CONFIG_MODE_Msk | GPIOTE_CONFIG_PSEL_Msk | GPIOTE_CONFIG_PORT_Msk)

void edge_time_start(
    if_gpio_handle_t input)
{
    const gpio_if_t *gpio = (const gpio_if_t *) if_gpio_get(input);
    /* PORT lies above PSEL, as in a PSEL register */
    uint32_t config = (GPIOTE_CONFIG_MODE_Event << GPIOTE_CONFIG_MODE_Pos) |
                      (gpio_get_psel(&gpio->header.header.rscs[GPIO_ARG_PIN]) << GPIOTE_CONFIG_PSEL_Pos);
    size_t i;

    /* The driver has chosen the channel of the pin */
    for (i = 0; i < sizeof(NRF_GPIOTE->CONFIG) / sizeof(NRF_GPIOTE->CONFIG[0]); i++) {
        if ((NRF_GPIOTE->CONFIG[i] & EDGE_TIME_PIN_MASK) == config) {
            NRF_PPI->CH[EDGE_TIME_PPI_CHANNEL].EEP = (uint32_t) &NRF_GPIOTE->EVENTS_IN[i];
            NRF_PPI->CH[EDGE_TIME_PPI_CHANNEL].TEP = (uint32_t) &NRF_TIMER4->TASKS_CAPTURE[EDGE_TIME_CC];
            NRF_PPI->CHENSET = 1UL << EDGE_TIME_PPI_CHANNEL;
            break;
        }
    }
}

uint32_t edge_time_us(
    void)
{
    return NRF_TIMER4->CC[EDGE_TIME_CC];
}
