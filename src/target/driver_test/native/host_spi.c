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
 * host_spi - an SPI bus without a clock, for the check of the driver tests without a board
 *
 * host_spi_loop has a wire from MOSI to MISO, and host_spi_open none. The environment variable host_spi_error gives the
 * place of a byte that host_spi_loop receives wrong.
 */

#include "target/driver_test/native/host_spi.h"

#include "core/peripheral.h"

#include <stdlib.h>
#include <string.h>

static int host_spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    return spi_select_configure(&((host_spi_if_t *) iface)->select, config);
}

static int host_spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    host_spi_if_t *spi = (host_spi_if_t *) iface;
    bool loop = strcmp(iface->header.peripheral->tag, "host_spi_loop") == 0;
    const char *error = getenv("host_spi_error");
    int i;

    spi_select_begin(&spi->select, cs);
    for (i = 0; rx_buf != NULL && i < length; i++) {
        rx_buf[i] = (loop && tx_buf != NULL) ? tx_buf[i] : 0xff;
        if (loop && error != NULL && i == atoi(error)) {
            rx_buf[i] ^= 0x10;
        }
    }
    spi_select_end(&spi->select, cs);
    return 0;
}

static void host_spi_release(
    if_spi_t *iface)
{
    spi_select_release(&((host_spi_if_t *) iface)->select);
}

int host_spi_init(
    if_header_t *iface)
{
    host_spi_if_t *spi = (host_spi_if_t *) iface;

    spi->header.configure = host_spi_configure;
    spi->header.transfer = host_spi_transfer;
    spi->header.release = host_spi_release;
    return 0;
}
