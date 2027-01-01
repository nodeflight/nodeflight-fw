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

#include "core/interface_types.h"

#include <stdint.h>

/*
 * The time of the edges at one input. On a chip whose hardware stores the time, a task reads it later without an error,
 * up to the next edge. Elsewhere, it is the time of the read, which is late by the time to start the task.
 */

/**
 * Starts with the next edge of an input. To be called after each configuration of it with GPIO_MODE_IN_EDGE
 */
void edge_time_start(if_gpio_handle_t input);

/**
 * Gets the time of the last edge in microseconds, for the task that its event wakes. Only differences have a meaning
 */
uint32_t edge_time_us(void);
