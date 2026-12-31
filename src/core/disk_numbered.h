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

#include "core/disk_file.h"

#include "ff.h"

#include <stdint.h>

/*
 * A directory of numbered files, one more with each start or recording: `/<disk>/<dir>/00042<suffix>`. The functions
 * return a FatFs result, FR_EXIST once every number is in use.
 *
 * All but disk_numbered_init() access the disk: the caller holds it with disk_access_hold(), and is no task of a
 * schedule or above it.
 */

/** Written by disk_numbered_init() */
typedef struct disk_numbered_s {
    /* The directory in dir_len bytes, and room for the name of a file */
    char *path;
    uint32_t dir_len;
    const char *suffix;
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
FRESULT disk_numbered_make_dir(disk_numbered_t *files);

/**
 * Finds the number after the highest in the directory, from 1, and creates a missing directory
 *
 * Apart from disk_numbered_create(), so that the search and the open file are not on the stack together.
 */
FRESULT disk_numbered_next(
    disk_numbered_t *files,
    uint32_t *next);

/**
 * Creates the file with the first free number from number on, and opens it as disk_file_open() for writing
 */
FRESULT disk_numbered_create(
    disk_numbered_t *files,
    uint32_t number,
    disk_file_t *file);
