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

#include "core/model_time.h"

/*
 * The model time of the native target under the control of a simulation, which alone uses these functions. Without one,
 * the model time is the clock of the host.
 */

/**
 * Makes the model time simulated, from 0 on
 *
 * It stands still between calls of model_time_set().
 */
void model_time_simulate(void);

/**
 * Sets the model time; valid after model_time_simulate()
 */
void model_time_set(model_time_t time);
