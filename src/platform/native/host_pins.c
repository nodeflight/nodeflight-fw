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
 * Claims its two pin resources and does nothing else; the unit tests use it to claim resources on the native build:
 *
 *   per pins host_pins pin_a00 pin_a01
 */

#include "platform/native/host_pins.h"

int host_pins_init(
    if_header_t *iface)
{
    return 0;
}
