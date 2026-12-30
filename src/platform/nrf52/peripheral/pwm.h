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
#include "platform/nrf52/peripheral/pwm_md.h"

#include "nrf.h"

#include "integration/rtos.h"

typedef struct pwm_def_s pwm_def_t;
typedef struct pwm_if_s pwm_if_t;

struct pwm_def_s {
    NRF_PWM_Type *reg;
    uint8_t unit;
    uint8_t channel;
    IRQn_Type irqn;
};

#define PWM_DEF(_UNIT, _CHANNEL)                                                              \
    (void *) &(const pwm_def_t)                                                               \
    {                                                                                         \
        .reg = NRF_PWM##_UNIT, .unit = _UNIT, .channel = _CHANNEL, .irqn = PWM##_UNIT##_IRQn, \
    }

/* Defined here, not in pwm.c: the generated pwm_md.c takes its size */
struct pwm_if_s {
    if_pwm_t header;

    /* Read by the interrupt once the channel is in the table of its unit. The member of u in use follows from mode */
    if_pwm_mode_t mode;
    union {
        /* PWM_MODE_CYCLIC: the width of the pulses, at most the period */
        volatile uint16_t width;
        /* PWM_MODE_TICK */
        rtos_event_t tick;
    } u;
};
