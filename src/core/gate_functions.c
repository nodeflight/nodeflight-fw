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
 * The table of the calls of integration/gate.h. A stage gives a number only, so it cannot choose another function.
 *
 * The casts to one type are valid as no C code calls a function by this table: gate_enter() of the target does, in
 * assembly, with the arguments in the registers in which each function takes them.
 */

#include "core/interface_types.h"
#include "core/log.h"
#include "core/scheduler.h"

#include "integration/gate.h"
#include "integration/rtos.h"

const gate_function_t gate_functions[GATE_COUNT] = {
    [GATE_RTOS_DELAY] = (gate_function_t) rtos_delay_kernel,
    [GATE_RTOS_TASK_NOTIFY_TAKE] = (gate_function_t) rtos_task_notify_take_kernel,
    [GATE_SC_TRIGGER_HANDLE] = (gate_function_t) sc_trigger_handle_kernel,
    [GATE_SC_WAIT_RUN] = (gate_function_t) sc_wait_run_kernel,
    [GATE_SC_NEXT_RUN] = (gate_function_t) sc_next_run_kernel,
    [GATE_LOG_SEND_LINE] = (gate_function_t) log_send_line_kernel,
    [GATE_IF_GPIO_SET_VALUE] = (gate_function_t) if_gpio_set_value_kernel,
    [GATE_IF_GPIO_GET_VALUE] = (gate_function_t) if_gpio_get_value_kernel,
    [GATE_IF_SERIAL_RX_READ] = (gate_function_t) if_serial_rx_read_kernel,
    [GATE_IF_PWM_SET_WIDTH] = (gate_function_t) if_pwm_set_width_kernel,
    [GATE_IF_PWM_SEND] = (gate_function_t) if_pwm_send_kernel,
    [GATE_IF_PWM_RECEIVE] = (gate_function_t) if_pwm_receive_kernel,
    [GATE_IF_SPI_CONFIGURE] = (gate_function_t) if_spi_configure_kernel,
    [GATE_IF_SPI_TRANSFER_ARGS] = (gate_function_t) if_spi_transfer_args_kernel,
};
