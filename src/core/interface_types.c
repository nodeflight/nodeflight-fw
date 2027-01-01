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
#include "integration/task_memory.h"

/*
 * The functions that a module calls with a handle. Not inline: each would repeat the lookup. A task of a stage gets here
 * through a gate (integration/gate.h)
 *
 * A driver of a serial port or an SPI, and the DMA that it starts, gets no address of a stage, but that of a buffer on the
 * stack of the gate. The functions with such a buffer are not inline: it would take the stack of the tasks of the firmware
 * too. A PWM driver has a buffer of its own, and copies the widths itself by integration/task_memory.h.
 */

int if_gpio_configure(
    if_gpio_handle_t handle,
    const if_gpio_cf_t *config)
{
    if_gpio_t *iface = if_gpio_get(handle);

    return iface->configure(iface, config);
}

FAST_CODE void if_gpio_set_value(
    if_gpio_handle_t handle,
    bool value)
{
    if (gate_has_kernel_rights()) {
        if_gpio_set_value_kernel(handle, value);
        return;
    }
    gate_call(GATE_IF_GPIO_SET_VALUE, handle.index, value, 0, 0);
}

FAST_CODE void if_gpio_set_value_kernel(
    if_gpio_handle_t handle,
    bool value)
{
    if_gpio_t *iface = if_gpio_get(handle);

    iface->set_value(iface, value);
}

FAST_CODE bool if_gpio_get_value(
    if_gpio_handle_t handle)
{
    if (gate_has_kernel_rights()) {
        return if_gpio_get_value_kernel(handle);
    }
    return (bool) gate_call(GATE_IF_GPIO_GET_VALUE, handle.index, 0, 0, 0);
}

FAST_CODE bool if_gpio_get_value_kernel(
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

static __attribute__((noinline)) int if_serial_rx_read_staged(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    uint8_t buffer[IF_SERIAL_STAGE_READ_MAX];
    int count;

    RTOS_ASSERT(dst_size >= 0);
    count = iface->rx_read(iface, buffer, dst_size < (int) sizeof(buffer) ? dst_size : (int) sizeof(buffer), timeout);
    if (count > 0) {
        task_memory_write(dst, buffer, count);
    }
    return count;
}

int if_serial_rx_read(
    if_serial_handle_t handle,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    if (gate_has_kernel_rights()) {
        return if_serial_rx_read_kernel(handle, dst, dst_size, timeout);
    }
    return (int) gate_call(GATE_IF_SERIAL_RX_READ, handle.index, (uintptr_t) dst, (uintptr_t) dst_size, timeout);
}

int if_serial_rx_read_kernel(
    if_serial_handle_t handle,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    if_serial_t *iface = if_serial_get(handle);

    return task_memory_is_trusted() ? iface->rx_read(iface, dst, dst_size, timeout)
                                    : if_serial_rx_read_staged(iface, dst, dst_size, timeout);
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
    if (gate_has_kernel_rights()) {
        if_pwm_set_width_kernel(handle, width);
        return;
    }
    gate_call(GATE_IF_PWM_SET_WIDTH, handle.index, width, 0, 0);
}

FAST_CODE void if_pwm_set_width_kernel(
    if_pwm_handle_t handle,
    uint32_t width)
{
    if_pwm_t *iface = if_pwm_get(handle);

    iface->set_width(iface, width);
}

FAST_CODE int if_pwm_send(
    if_pwm_handle_t handle,
    const uint32_t *widths,
    uint16_t count)
{
    if (gate_has_kernel_rights()) {
        return if_pwm_send_kernel(handle, widths, count);
    }
    return (int) gate_call(GATE_IF_PWM_SEND, handle.index, (uintptr_t) widths, count, 0);
}

FAST_CODE int if_pwm_send_kernel(
    if_pwm_handle_t handle,
    const uint32_t *widths,
    uint16_t count)
{
    if_pwm_t *iface = if_pwm_get(handle);

    return iface->send(iface, widths, count);
}

FAST_CODE int if_pwm_receive(
    if_pwm_handle_t handle,
    uint32_t *widths,
    uint16_t count)
{
    if (gate_has_kernel_rights()) {
        return if_pwm_receive_kernel(handle, widths, count);
    }
    return (int) gate_call(GATE_IF_PWM_RECEIVE, handle.index, (uintptr_t) widths, count, 0);
}

FAST_CODE int if_pwm_receive_kernel(
    if_pwm_handle_t handle,
    uint32_t *widths,
    uint16_t count)
{
    if_pwm_t *iface = if_pwm_get(handle);

    return iface->receive(iface, widths, count);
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
    if (gate_has_kernel_rights()) {
        return if_spi_configure_kernel(handle, config);
    }
    return (int) gate_call(GATE_IF_SPI_CONFIGURE, handle.index, (uintptr_t) config, 0, 0);
}

int if_spi_configure_kernel(
    if_spi_handle_t handle,
    const if_spi_cf_t *config)
{
    if_spi_t *iface = if_spi_get(handle);
    if_spi_cf_t copy;

    task_memory_read(&copy, config, sizeof(copy));
    return iface->configure(iface, &copy);
}

FAST_CODE static __attribute__((noinline)) int if_spi_transfer_staged(
    if_spi_t *iface,
    const if_spi_transfer_args_t *args)
{
    if_spi_transfer_args_t copy;
    uint8_t tx[IF_SPI_STAGE_TRANSFER_MAX];
    uint8_t rx[IF_SPI_STAGE_TRANSFER_MAX];
    int status;

    /* Another task of the stage can change the arguments meanwhile */
    task_memory_read(&copy, args, sizeof(copy));
    RTOS_ASSERT(copy.length >= 0 && copy.length <= IF_SPI_STAGE_TRANSFER_MAX);
    if (copy.tx_buf != NULL) {
        task_memory_read(tx, copy.tx_buf, copy.length);
    }
    status = iface->transfer(
        iface, copy.tx_buf != NULL ? tx : NULL, copy.rx_buf != NULL ? rx : NULL, copy.length, copy.cs);
    if (status == 0 && copy.rx_buf != NULL) {
        task_memory_write(copy.rx_buf, rx, copy.length);
    }
    return status;
}

FAST_CODE int if_spi_transfer_args(
    if_spi_handle_t handle,
    const if_spi_transfer_args_t *args)
{
    if (gate_has_kernel_rights()) {
        return if_spi_transfer_args_kernel(handle, args);
    }
    return (int) gate_call(GATE_IF_SPI_TRANSFER_ARGS, handle.index, (uintptr_t) args, 0, 0);
}

FAST_CODE int if_spi_transfer_args_kernel(
    if_spi_handle_t handle,
    const if_spi_transfer_args_t *args)
{
    if_spi_t *iface = if_spi_get(handle);

    return task_memory_is_trusted() ? iface->transfer(iface, args->tx_buf, args->rx_buf, args->length, args->cs)
                                    : if_spi_transfer_staged(iface, args);
}

void if_spi_release(
    if_spi_handle_t handle)
{
    if_spi_t *iface = if_spi_get(handle);

    iface->release(iface);
}
