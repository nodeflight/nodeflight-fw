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

#include "core/disk_int.h"
#include "core/disk_access.h"

#include <string.h>

extern const uint8_t __l1conf_start[];
extern const uint8_t __l1conf_end[];

static int disk_int_initialize(
    void *storage)
{
    return 0;
}

static bool disk_int_is_ready(
    void *storage)
{
    return true;
}

static int disk_int_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    const uint8_t *src = __l1conf_start + DISK_ACCESS_SECTOR_SIZE * sector;

    if (src + DISK_ACCESS_SECTOR_SIZE * count > __l1conf_end) {
        return -1;
    }
    memcpy(dst, src, DISK_ACCESS_SECTOR_SIZE * count);
    return 0;
}

static int disk_int_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    return -1;
}

static int disk_int_sync(
    void *storage)
{
    return 0;
}

static int disk_int_get_sector_count(
    void *storage,
    uint32_t *count)
{
    *count = (uint32_t) (__l1conf_end - __l1conf_start) / DISK_ACCESS_SECTOR_SIZE;
    return 0;
}

static const disk_driver_t disk_int_driver = {
    .read_only = true,
    .initialize = disk_int_initialize,
    .is_ready = disk_int_is_ready,
    .read = disk_int_read,
    .write = disk_int_write,
    .sync = disk_int_sync,
    .get_sector_count = disk_int_get_sector_count,
};

int disk_int_init(
    void)
{
    return disk_access_register(&disk_int_driver, "int", NULL);
}
