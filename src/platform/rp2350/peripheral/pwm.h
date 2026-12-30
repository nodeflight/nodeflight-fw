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

#include <stdint.h>

#include "core/interface_types.h"
#include "platform/rp2350/peripheral/pwm_md.h"

#include "integration/rtos.h"

typedef struct pwm_def_s pwm_def_t;
typedef struct pwm_if_s pwm_if_t;

struct pwm_def_s {
    uint8_t slice;
    uint8_t channel; /* 0 is A, 1 is B */
};

#define PWM_DEF(_SLICE, _CHANNEL)                 \
    (void *) &(const pwm_def_t)                   \
    {                                             \
        .slice = (_SLICE), .channel = (_CHANNEL), \
    }

/* Defined here, not in pwm.c: the generated pwm_md.c takes its size */
struct pwm_if_s {
    if_pwm_t header;
    pwm_def_t def; /* Keep a copy for quick access. Just a few bytes */

    /* PWM_MODE_TICK: read by the interrupt while the channel is in the table of its slice */
    rtos_event_t tick;
};
