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
 * An input record of the batch mode: a file whose channels feed the inputs of the same name. A value holds until the
 * time of the next sample (zero-order hold), the last one to the end. Time 0 of the simulation is the first sample.
 *
 * Only the driver uses the files. A file that cannot be read or that is malformed ends the process.
 */

#pragma once

#include "simulation/sim_in.h"

#include <stdbool.h>
#include <stdint.h>
#include <sys/stat.h>

typedef struct sim_file_in_s sim_file_in_t;

/**
 * Opens a file and adds it to the list files
 *
 * @return the new list
 */
sim_file_in_t *sim_file_in_open(
    sim_file_in_t *files,
    const char *path);

/**
 * Returns the number of channels in the list that feed an input
 */
uint32_t sim_file_in_count_sources(
    const sim_file_in_t *files,
    const sim_in_t *in);

/**
 * Returns true if st is a file of the list
 */
bool sim_file_in_has(
    const sim_file_in_t *files,
    const struct stat *st);

/**
 * Gives the inputs the values of time_us, which does not go back
 */
void sim_file_in_advance_all(
    sim_file_in_t *files,
    uint64_t time_us);
