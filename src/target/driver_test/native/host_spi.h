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
#include "core/spi_select.h"
#include "target/driver_test/native/host_spi_md.h"

typedef struct host_spi_if_s host_spi_if_t;

/* Defined here, not in host_spi.c: the generated host_spi_md.c takes its size */
struct host_spi_if_s {
    if_spi_t header;
    spi_select_t select;
};
