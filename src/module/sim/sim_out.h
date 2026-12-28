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
 * The recorded values of a simulation, one per `mod` line of `sim_out_f` or `sim_out_b`. The batch mode samples them on their schedule
 * (sim_file_out.c).
 */

#pragma once

#include "core/link.h"
#include "core/scheduler.h"

typedef struct sim_out_s sim_out_t;

/**
 * Returns the recorded value after out, in the order of the `mod` lines, the first one for NULL; NULL after the last
 */
sim_out_t *sim_out_get_next(const sim_out_t *out);

const char *sim_out_get_name(const sim_out_t *out);

sc_t *sim_out_get_schedule(const sim_out_t *out);

/**
 * Returns LK_TYPE_FLOAT or LK_TYPE_BOOL
 */
lk_type_t sim_out_get_type(const sim_out_t *out);

/**
 * Returns the storage of the value, of the type of sim_out_get_type(); valid once the stage of the module has started
 */
const void *sim_out_get_value_ptr(const sim_out_t *out);
