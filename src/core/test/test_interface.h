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

#include "core/interface.h"
#include "integration/rtos.h"

/**
 * Returns a handle of an interface of the test, for the arguments of a module
 */
static inline if_handle_t test_if_handle(
    if_header_t *iface,
    pp_type_t type)
{
    if_handle_t handle = {0};

    RTOS_ASSERT(if_register(iface, type, &handle) == 0);
    return handle;
}
