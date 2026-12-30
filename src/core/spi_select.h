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

#include "core/interface_types.h"
#include "integration/rtos.h"

#include <stdbool.h>
#include <stdint.h>

/*
 * The chip select of an SPI driver, a field of its interface. The functions are inline: a gyro transfers at 8 kHz.
 */
typedef struct spi_select_s {
    if_gpio_t *cs;
    uint8_t hold_us;
} spi_select_t;

/**
 * Takes the chip select from the configuration and raises it
 *
 * @return 0, or -1 after the pin has reported the reason with cf_error()
 */
static inline int spi_select_configure(
    spi_select_t *select,
    const if_spi_cf_t *config)
{
    select->cs = if_gpio_get(config->cs);
    select->hold_us = config->cs_hold_us;
    /* The level before the output, so the device sees no low pulse */
    select->cs->set_value(select->cs, true);
    return select->cs->configure(
        select->cs,
        &(const if_gpio_cf_t) {
            .mode = GPIO_MODE_OUT,
        });
}

static inline void spi_select_release(
    const spi_select_t *select)
{
    if (select->hold_us != 0) {
        rtos_busy_wait_us(select->hold_us);
    }
    select->cs->set_value(select->cs, true);
}

/**
 * Sets the chip select before the first clock of a transfer
 */
static inline void spi_select_begin(
    const spi_select_t *select,
    if_spi_cs_t cs)
{
    select->cs->set_value(select->cs, cs == SPI_CS_OFF);
}

/**
 * Sets the chip select after a transfer, also a failed one. The bus is idle
 */
static inline void spi_select_end(
    const spi_select_t *select,
    if_spi_cs_t cs)
{
    if (cs == SPI_CS_RELEASE) {
        spi_select_release(select);
    }
}
