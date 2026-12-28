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
 * The inputs of a simulation, one per `mod` line of `sim_in_f` or `sim_in_b`. The value comes from a record (sim_file_in.c) or from
 * the host (sim_set_input_float(), sim_set_input_bool()), and the module takes it over at each run of its schedule.
 */

#pragma once

#include "core/link.h"

#include <stdbool.h>

typedef struct sim_in_s sim_in_t;

/**
 * Returns the input after in, in the order of the `mod` lines, the first one for NULL; NULL after the last
 */
sim_in_t *sim_in_get_next(const sim_in_t *in);

/**
 * Returns the input of a name, or NULL for an unknown one
 */
sim_in_t *sim_in_get_by_name(const char *name);

const char *sim_in_get_name(const sim_in_t *in);

/**
 * Returns LK_TYPE_FLOAT or LK_TYPE_BOOL
 */
lk_type_t sim_in_get_type(const sim_in_t *in);

/**
 * Sets the value that the output of a `sim_in_f` takes at the next run of the schedule
 *
 * @return false for an input of another type, which stays as it is
 */
bool sim_in_set_float(
    sim_in_t *in,
    float value);

/**
 * Sets the value that the output of a `sim_in_b` takes at the next run of the schedule
 *
 * @return false for an input of another type, which stays as it is
 */
bool sim_in_set_bool(
    sim_in_t *in,
    bool value);
