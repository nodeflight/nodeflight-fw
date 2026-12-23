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

#include <stdbool.h>
#include <stdint.h>

typedef struct disk_access_s disk_access_t;

#include "ff.h"
#include "diskio.h"

struct disk_access_s {
    const char *name;

    DSTATUS (*initialize)(
        void *storage);

    DSTATUS (*status)(
        void *storage);

    DRESULT (*read)(
        void *storage,
        BYTE *buff,
        LBA_t sector,
        UINT count);

    DRESULT (*write) (
        void *storage,
        const BYTE *buff,
        LBA_t sector,
        UINT count);

    DRESULT (*ioctl) (
        void *storage,
        BYTE cmd,
        void *buff);

    void *storage;
};

void disk_access_init(
    void);

int disk_access_register(
    disk_access_t *dacc);

/**
 * Finds a registered disk
 *
 * @param name  Name of the disk, as the volume name without the slash
 *
 * @return the disk, or NULL if no disk has that name
 */
disk_access_t *disk_access_get(
    const char *name);

/**
 * Returns the registered disk at index, from 0 in the order of registration, or NULL at or after the last one
 */
disk_access_t *disk_access_get_by_index(
    uint16_t index);

/**
 * Returns true for a disk that cannot be written: its status has STA_PROTECT
 */
bool disk_access_is_read_only(
    const disk_access_t *dacc);
