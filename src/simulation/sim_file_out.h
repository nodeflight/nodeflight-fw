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
 * An output record of the batch mode: one file per schedule with a `sim_out_f` or `sim_out_b`, `<directory>/<schedule>.nfrec`. A record
 * holds the samples of one schedule, as the runs of different schedules have times and numbers of their own.
 *
 * Only the driver uses the files. A file that cannot be written ends the process.
 */

#pragma once

#include "simulation/sim_file_in.h"

typedef struct sim_file_out_s sim_file_out_t;

/**
 * Creates the files and starts to sample; an existing file is replaced, unless it is one of inputs, which ends the
 * process
 *
 * @return the list of the files
 */
sim_file_out_t *sim_file_out_open_all(
    const char *dir,
    const sim_file_in_t *inputs);

/**
 * Takes the samples of the last run; called after each run of the driver
 */
void sim_file_out_drain_all(sim_file_out_t *files);

/**
 * Writes the rest of the samples and closes the files
 */
void sim_file_out_close_all(sim_file_out_t *files);
