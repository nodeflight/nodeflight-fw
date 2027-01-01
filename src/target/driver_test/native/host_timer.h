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
#include "core/scheduler.h"
#include "target/driver_test/native/host_timer_md.h"

#include <stdint.h>

typedef struct host_timer_if_s host_timer_if_t;

/* Defined here, not in host_timer.c: the generated host_timer_md.c takes its size */
struct host_timer_if_s {
    if_pwm_t header;
    /* 0 until the timer is configured */
    uint32_t period_ms;
    sc_trigger_t trigger;
    host_timer_if_t *next;
};
