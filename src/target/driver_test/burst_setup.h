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

#include <stdbool.h>
#include <stdint.h>

/*
 * The setup of a burst for the next start. A driver reserves the buffer of a burst, which is possible only during the
 * load, and keeps its first setup until a restart. So a script stores the setup of a case here, and restarts the board.
 */
typedef struct burst_setup_s {
    /* PWM_MODE_BURST or PWM_MODE_BURST_CAPTURE */
    if_pwm_mode_t mode;
    uint32_t rate;
    uint16_t pulses;
} burst_setup_t;

/**
 * Keeps a setup over the next reset
 *
 * @return 0, or -1 on a chip for which the driver tests have no place that survives a reset
 */
int burst_setup_store(const burst_setup_t *setup);

/**
 * Takes the stored setup, which later starts do not get again
 *
 * @return false without a stored setup, which leaves setup as it is
 */
bool burst_setup_take(burst_setup_t *setup);
