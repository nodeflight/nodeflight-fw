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

#include "core/file.h"

#include <stdint.h>

/*
 * A directory of numbered files, one more with each start or recording: `/<disk>/<dir>/00042<suffix>`
 *
 * disk_numbered_make_dir() and disk_numbered_create() access the disk, as the functions of core/file.h.
 */

/** Written by disk_numbered_init() */
typedef struct disk_numbered_s {
    /* The directory in dir_len bytes, and room for the name of a file */
    char *path;
    uint32_t dir_len;
    const char *suffix;
    /* For the search of the highest number */
    file_dir_t *dir;
} disk_numbered_t;

/**
 * Sets the path to the directory
 *
 * @param disk name of the disk, such as ext
 * @param suffix such as ".txt"; a constant
 * @return 0, or -1 after reporting it as rtos_alloc()
 */
__attribute__((warn_unused_result)) int disk_numbered_init(
    disk_numbered_t *files,
    const char *disk,
    const char *dir,
    const char *suffix);

/**
 * Returns the path of the last file that disk_numbered_create() tried, or of the directory without one
 */
const char *disk_numbered_get_path(const disk_numbered_t *files);

/**
 * Creates the directory if it is missing, and sets the path to it
 */
file_status_t disk_numbered_make_dir(disk_numbered_t *files);

/**
 * Creates the file with the number after the highest in the directory, from 1, and opens it with FILE_MODE_CREATE
 *
 * Creates a missing directory.
 *
 * @return FILE_EXISTS once every number is in use
 */
file_status_t disk_numbered_create(
    disk_numbered_t *files,
    file_t *file);
