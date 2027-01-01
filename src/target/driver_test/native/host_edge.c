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
 * host_edge - the input at the line of host_pwm, for the check of the driver tests without a board
 */

#include "target/driver_test/native/host_edge.h"

#include "target/driver_test/native/host_pwm.h"

static int host_edge_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    host_edge_if_t *input = (host_edge_if_t *) iface;

    switch (config->mode) {
    case GPIO_MODE_OUT:
        return -1;
    case GPIO_MODE_IN:
        input->pull = config->u.in.pull;
        host_pwm_set_event(GPIO_EDGE_BOTH, (rtos_event_t) {0});
        break;
    case GPIO_MODE_IN_EDGE:
        input->pull = config->u.in_edge.pull;
        host_pwm_set_event(config->u.in_edge.edge, config->u.in_edge.event);
        break;
    }
    return 0;
}

static void host_edge_set_value(
    if_gpio_t *iface,
    bool value)
{
}

static bool host_edge_get_value(
    if_gpio_t *iface)
{
    return host_pwm_get_line(((host_edge_if_t *) iface)->pull);
}

int host_edge_init(
    if_header_t *iface)
{
    host_edge_if_t *input = (host_edge_if_t *) iface;

    input->header.configure = host_edge_configure;
    input->header.set_value = host_edge_set_value;
    input->header.get_value = host_edge_get_value;
    return 0;
}
