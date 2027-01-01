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

#include "core/disk_numbered.h"
#include "integration/rtos.h"

#include "tinyprintf.h"

#include <string.h>

#define DISK_NUMBERED_DIGITS 5
#define DISK_NUMBERED_MAX    99999

int disk_numbered_init(
    disk_numbered_t *files,
    const char *disk,
    const char *dir,
    const char *suffix)
{
    uint32_t size;

    files->suffix = suffix;
    files->dir_len = (uint32_t) (strlen(disk) + strlen(dir)) + sizeof("//") - 1;
    size = files->dir_len + sizeof("/") + DISK_NUMBERED_DIGITS + (uint32_t) strlen(suffix);
    if (rtos_alloc((void **) &files->path, size) < 0) {
        return -1;
    }
    tfp_snprintf(files->path, size, "/%s/%s", disk, dir);
    files->dir = file_dir_alloc();
    return (files->dir == NULL) ? -1 : 0;
}

const char *disk_numbered_get_path(
    const disk_numbered_t *files)
{
    return files->path;
}

file_status_t disk_numbered_make_dir(
    disk_numbered_t *files)
{
    file_status_t res;

    files->path[files->dir_len] = '\0';
    res = file_make_dir(files->path);
    /* Another task can have created it */
    return (res == FILE_EXISTS) ? FILE_OK : res;
}

/**
 * Returns the number of a file name, or 0 for another name; FatFs compares names without case
 */
static uint32_t disk_numbered_parse_name(
    const char *suffix,
    const char *name)
{
    uint32_t number = 0;
    uint8_t i;

    for (i = 0; i < DISK_NUMBERED_DIGITS; i++, name++) {
        if (*name < '0' || *name > '9') {
            return 0;
        }
        number = number * 10 + (uint32_t) (*name - '0');
    }
    for (; *suffix != '\0'; suffix++, name++) {
        if (*name != *suffix && (*suffix == '.' || *name != *suffix - 'a' + 'A')) {
            return 0;
        }
    }
    return (*name == '\0') ? number : 0;
}

/**
 * Finds the number after the highest in the directory, from 1, and sets the path to the directory
 */
static file_status_t disk_numbered_next(
    disk_numbered_t *files,
    uint32_t *next)
{
    /* A cut name has too many characters for a number and the suffix */
    char name[32];
    file_info_t info;
    file_status_t res;
    uint32_t number;

    *next = 1;
    files->path[files->dir_len] = '\0';
    res = file_dir_open(files->dir, files->path);
    if (res == FILE_NOT_FOUND) {
        return disk_numbered_make_dir(files);
    }
    while (res == FILE_OK) {
        res = file_dir_read(files->dir, name, sizeof(name), &info);
        if (res != FILE_OK || name[0] == '\0') {
            break;
        }
        number = disk_numbered_parse_name(files->suffix, name);
        if (number >= *next) {
            *next = number + 1;
        }
    }
    return res;
}

file_status_t disk_numbered_create(
    disk_numbered_t *files,
    file_t *file)
{
    uint32_t number;
    file_status_t res = disk_numbered_next(files, &number);

    if (res != FILE_OK) {
        return res;
    }
    /* Another task can take the number after the search */
    for (; number <= DISK_NUMBERED_MAX; number++) {
        tfp_snprintf(
            &files->path[files->dir_len],
            sizeof("/") + DISK_NUMBERED_DIGITS + strlen(files->suffix),
            "/%05lu%s",
            (unsigned long) number,
            files->suffix);
        res = file_open(file, files->path, FILE_MODE_CREATE);
        if (res != FILE_EXISTS) {
            return res;
        }
    }
    return FILE_EXISTS;
}
