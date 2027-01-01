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
 * host_level - a pin that keeps its level, for the check of the driver tests without a board
 */

#include "target/driver_test/native/host_level.h"

static int host_level_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    return 0;
}

static void host_level_set_value(
    if_gpio_t *iface,
    bool value)
{
    ((host_level_if_t *) iface)->level = value;
}

static bool host_level_get_value(
    if_gpio_t *iface)
{
    return ((host_level_if_t *) iface)->level;
}

int host_level_init(
    if_header_t *iface)
{
    host_level_if_t *pin = (host_level_if_t *) iface;

    pin->header.configure = host_level_configure;
    pin->header.set_value = host_level_set_value;
    pin->header.get_value = host_level_get_value;
    return 0;
}
