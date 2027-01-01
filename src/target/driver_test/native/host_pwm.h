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
#include "integration/rtos.h"
#include "target/driver_test/native/host_pwm_md.h"

#include <stdbool.h>

typedef struct host_pwm_if_s host_pwm_if_t;

/* Defined here, not in host_pwm.c: the generated host_pwm_md.c takes its size */
struct host_pwm_if_s {
    if_pwm_t header;
};

/**
 * Returns the level of the line, that of the pull resistor while nothing drives it
 */
bool host_pwm_get_line(if_gpio_pull_t pull);

/**
 * Notifies a task of the edges of the line
 *
 * @param event without a task for none
 */
void host_pwm_set_event(
    if_gpio_edge_t edge,
    rtos_event_t event);
