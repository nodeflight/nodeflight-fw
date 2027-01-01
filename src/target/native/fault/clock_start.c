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

#include "target/native/fault/clock_start.h"

#include <stddef.h>
#include <stdlib.h>

time_t clock_start_get_sec(
    void)
{
    const char *text = getenv("NODEFLIGHT_FAULT_CLOCK_S");

    return (text != NULL) ? (time_t) strtoul(text, NULL, 10) : 0;
}
