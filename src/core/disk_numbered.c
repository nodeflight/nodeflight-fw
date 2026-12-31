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
    return 0;
}

const char *disk_numbered_get_path(
    const disk_numbered_t *files)
{
    return files->path;
}

FRESULT disk_numbered_make_dir(
    disk_numbered_t *files)
{
    FRESULT res;

    files->path[files->dir_len] = '\0';
    res = f_mkdir(files->path);
    /* Another task can have created it */
    return (res == FR_EXIST) ? FR_OK : res;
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

/* Not inlined, as its buffers would stay on the stack of the caller */
__attribute__((noinline)) FRESULT disk_numbered_next(
    disk_numbered_t *files,
    uint32_t *next)
{
    uint32_t number;
    FILINFO fno;
    FRESULT res;
    DIR dir;

    *next = 1;
    files->path[files->dir_len] = '\0';
    res = f_opendir(&dir, files->path);
    if (res == FR_NO_PATH) {
        return disk_numbered_make_dir(files);
    }
    while (res == FR_OK) {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == '\0') {
            break;
        }
        number = disk_numbered_parse_name(files->suffix, fno.fname);
        if (number >= *next) {
            *next = number + 1;
        }
    }
    f_closedir(&dir);
    return res;
}

FRESULT disk_numbered_create(
    disk_numbered_t *files,
    uint32_t number,
    disk_file_t *file)
{
    FRESULT res;

    /* Another task can take the number after the search */
    for (; number <= DISK_NUMBERED_MAX; number++) {
        tfp_snprintf(
            &files->path[files->dir_len],
            sizeof("/") + DISK_NUMBERED_DIGITS + strlen(files->suffix),
            "/%05lu%s",
            (unsigned long) number,
            files->suffix);
        res = disk_file_open(file, files->path, FA_WRITE | FA_CREATE_NEW);
        if (res != FR_EXIST) {
            return res;
        }
    }
    return FR_EXIST;
}
