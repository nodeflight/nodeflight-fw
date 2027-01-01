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
 * host_pins - two pins of the host, without hardware
 *
 * Claims its two pin resources, and accepts every setting and level without an effect; the tests use it to claim
 * resources on the native build:
 *
 *   per pins host_pins pin_a00 pin_a01
 */

#include "target/native/host_pins.h"

static int host_pins_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    return 0;
}

static void host_pins_set_value(
    if_gpio_t *iface,
    bool value)
{
}

static bool host_pins_get_value(
    if_gpio_t *iface)
{
    return false;
}

int host_pins_init(
    if_header_t *iface)
{
    if_gpio_t *pins = &((host_pins_if_t *) iface)->header;

    pins->configure = host_pins_configure;
    pins->set_value = host_pins_set_value;
    pins->get_value = host_pins_get_value;
    return 0;
}
