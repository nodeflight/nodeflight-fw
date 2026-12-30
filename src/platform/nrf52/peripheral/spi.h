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

#include "core/interface_types.h"
#include "core/spi_select.h"
#include "platform/nrf52/peripheral/spi_md.h"

#include "integration/rtos.h"

#include "nrf.h"

typedef struct spi_def_s spi_def_t;
typedef struct spi_if_s spi_if_t;

struct spi_def_s {
    NRF_SPIM_Type *reg;
    uint8_t id;
    IRQn_Type irqn;
};

#define SPI_DEF(_REG, _ID, _IRQN)              \
    (void *) &(const spi_def_t)                \
    {                                          \
        .reg = _REG, .id = _ID, .irqn = _IRQN, \
    }

#define SPI_BOUNCE_SIZE 64

/* Defined here, not in spi.c: the generated spi_md.c takes its size */
struct spi_if_s {
    if_spi_t header;
    spi_select_t select;

    /* The task in a transfer; NULL once the transfer has ended */
    rtos_task_t *volatile current_task;

    /*
     * RAM for the EasyDMA where the caller has none: the copy of a tx buffer in flash, or the sink of a transfer
     * without a buffer
     */
    uint8_t bounce[SPI_BOUNCE_SIZE];
};
