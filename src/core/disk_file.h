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

#include "ff.h"

#include <stdbool.h>

typedef struct disk_file_s disk_file_t;

/**
 * A file open for writing, owned by the caller and registered from disk_file_open() to disk_file_close()
 *
 * The caller reads and writes through fil, and never closes it with f_close().
 */
struct disk_file_s {
    disk_file_t *next;
    FIL fil;
};

/*
 * The functions below refuse with FR_LOCKED to change a file that is open for writing, and then leave it as it is. Every
 * writer on a disk uses them; f_open() for reading needs none. They wait for a FatFs call of another task, so no task of
 * a schedule or above it calls them.
 */

/**
 * Creates the mutex of the files; before the first task that opens one
 */
void disk_file_init(void);

/**
 * Opens a file for writing and registers it; a failure registers nothing
 *
 * The volume is held (disk_access_hold()) until after disk_file_close().
 *
 * @param mode  mode of f_open(), with FA_WRITE
 */
FRESULT disk_file_open(
    disk_file_t *file,
    const char *path,
    BYTE mode);

/**
 * Closes a file of disk_file_open(); it is no longer registered after a failure either
 */
FRESULT disk_file_close(disk_file_t *file);

/**
 * Removes a file or an empty directory, as f_unlink()
 *
 * @param probe  no open file; overwritten
 */
FRESULT disk_file_remove(
    const char *path,
    FIL *probe);

/**
 * Renames a file or a directory, as f_rename()
 *
 * @param replace  true to remove an existing file `to`; an existing directory `to` still gives FR_EXIST
 * @param probe    no open file; overwritten
 */
FRESULT disk_file_rename(
    const char *from,
    const char *to,
    bool replace,
    FIL *probe);
