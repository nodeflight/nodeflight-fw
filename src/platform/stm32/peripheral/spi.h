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
#include "platform/stm32/peripheral/spi_md.h"

#include "integration/rtos.h"

typedef struct spi_def_s spi_def_t;
typedef struct spi_if_s spi_if_t;

struct spi_def_s {
    SPI_TypeDef *reg;
    uint16_t id;
    int16_t IRQn;
};

#define SPI_DEF(_ID) \
    (void *) &(const spi_def_t) { \
        .reg = SPI ## _ID, \
        .id = _ID - 1, \
        .IRQn = SPI ## _ID ## _IRQn \
    }

/* Defined here, not in spi.c: the generated spi_md.c takes its size */
struct spi_if_s {
    if_spi_t header;
    spi_def_t def;

    const uint8_t *tx_ptr;
    int tx_left;

    uint8_t *rx_ptr;
    int rx_left;

    /* The task in spi_transfer(); NULL once the transfer has ended */
    rtos_task_t *volatile current_task;
};
