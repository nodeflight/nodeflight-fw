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

#include "core/interface_types.h"

#include "integration/fast_code.h"

/*
 * The functions that a module calls with a handle. Not inline: each would repeat the lookup
 */

int if_gpio_configure(
    if_gpio_handle_t handle,
    const if_gpio_cf_t *config)
{
    if_gpio_t *iface = if_gpio_get(handle);

    return iface->configure(iface, config);
}

void if_gpio_set_value(
    if_gpio_handle_t handle,
    bool value)
{
    if_gpio_t *iface = if_gpio_get(handle);

    iface->set_value(iface, value);
}

bool if_gpio_get_value(
    if_gpio_handle_t handle)
{
    if_gpio_t *iface = if_gpio_get(handle);

    return iface->get_value(iface);
}

int if_serial_configure(
    if_serial_handle_t handle,
    const if_serial_cf_t *config)
{
    if_serial_t *iface = if_serial_get(handle);

    return iface->configure(iface, config);
}

int if_serial_tx_write(
    if_serial_handle_t handle,
    const void *buf,
    int bytes)
{
    if_serial_t *iface = if_serial_get(handle);

    return iface->tx_write(iface, buf, bytes);
}

void if_serial_tx_wait_done(
    if_serial_handle_t handle,
    rtos_tick_t timeout)
{
    if_serial_t *iface = if_serial_get(handle);

    iface->tx_wait_done(iface, timeout);
}

int if_serial_rx_read(
    if_serial_handle_t handle,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    if_serial_t *iface = if_serial_get(handle);

    return iface->rx_read(iface, dst, dst_size, timeout);
}

int if_pwm_configure(
    if_pwm_handle_t handle,
    const if_pwm_cf_t *config)
{
    if_pwm_t *iface = if_pwm_get(handle);

    return iface->configure(iface, config);
}

uint32_t if_pwm_get_period_ticks(
    if_pwm_handle_t handle)
{
    if_pwm_t *iface = if_pwm_get(handle);

    return iface->get_period_ticks(iface);
}

float if_pwm_get_period_sec(
    if_pwm_handle_t handle)
{
    if_pwm_t *iface = if_pwm_get(handle);

    return iface->get_period_sec(iface);
}

FAST_CODE void if_pwm_set_width(
    if_pwm_handle_t handle,
    uint32_t width)
{
    if_pwm_t *iface = if_pwm_get(handle);

    iface->set_width(iface, width);
}

FAST_CODE int if_pwm_send(
    if_pwm_handle_t handle,
    const uint32_t *widths)
{
    if_pwm_t *iface = if_pwm_get(handle);

    return iface->send(iface, widths);
}

FAST_CODE int if_pwm_receive(
    if_pwm_handle_t handle,
    uint32_t *widths)
{
    if_pwm_t *iface = if_pwm_get(handle);

    return iface->receive(iface, widths);
}

uint32_t if_spi_get_min_baud_rate(
    if_spi_handle_t handle)
{
    const if_spi_t *iface = if_spi_get(handle);

    return iface->get_min_baud_rate(iface);
}

int if_spi_configure(
    if_spi_handle_t handle,
    const if_spi_cf_t *config)
{
    if_spi_t *iface = if_spi_get(handle);

    return iface->configure(iface, config);
}

int if_spi_transfer(
    if_spi_handle_t handle,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    if_spi_t *iface = if_spi_get(handle);

    return iface->transfer(iface, tx_buf, rx_buf, length, cs);
}

void if_spi_release(
    if_spi_handle_t handle)
{
    if_spi_t *iface = if_spi_get(handle);

    iface->release(iface);
}
