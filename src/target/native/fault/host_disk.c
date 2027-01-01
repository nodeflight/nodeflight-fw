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
 * host_disk - a writable disk on a file of the host, for the target `fault` and the native driver tests
 *
 *   mod ext host_disk
 */

#include "core/config.h"
#include "core/disk_access.h"
#include "core/module.h"
#include "integration/rtos.h"
#include "target/native/fault/host_disk_md.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

/* One disk per process */
static int host_disk_fd = -1;

/* The sectors up to the one at which the power ends, 0 for none. Of the task that writes: FatFs locks the volume */
static long host_disk_writes_left;

/**
 * Ends the process before the last sector that it may not write; the disk keeps the sectors before
 */
static void host_disk_count_write(
    void)
{
    if (host_disk_writes_left > 0 && --host_disk_writes_left == 0) {
        dprintf(STDERR_FILENO, "power off at %lu ms\n", (unsigned long) rtos_ticks_to_ms(rtos_tick_count()));
        _exit(EXIT_SUCCESS);
    }
}

static int host_disk_initialize(
    void *storage)
{
    return 0;
}

static bool host_disk_is_ready(
    void *storage)
{
    return true;
}

/* A signal, such as the tick of FreeRTOS, does not interrupt the access to a regular file */
static int host_disk_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    size_t size = (size_t) count * DISK_ACCESS_SECTOR_SIZE;

    return pread(host_disk_fd, dst, size, (off_t) sector * DISK_ACCESS_SECTOR_SIZE) == (ssize_t) size ? 0 : -1;
}

static int host_disk_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    uint32_t i;

    for (i = 0; i < count; i++) {
        host_disk_count_write();
        if (pwrite(
                host_disk_fd,
                &src[i * DISK_ACCESS_SECTOR_SIZE],
                DISK_ACCESS_SECTOR_SIZE,
                (off_t) (sector + i) * DISK_ACCESS_SECTOR_SIZE) != DISK_ACCESS_SECTOR_SIZE) {
            return -1;
        }
    }
    return 0;
}

static int host_disk_sync(
    void *storage)
{
    return 0;
}

static int host_disk_get_sector_count(
    void *storage,
    uint32_t *count)
{
    struct stat st;

    if (fstat(host_disk_fd, &st) != 0) {
        return -1;
    }
    *count = (uint32_t) (st.st_size / DISK_ACCESS_SECTOR_SIZE);
    return 0;
}

static const disk_driver_t host_disk_driver = {
    .read_only = false,
    .initialize = host_disk_initialize,
    .is_ready = host_disk_is_ready,
    .read = host_disk_read,
    .write = host_disk_write,
    .sync = host_disk_sync,
    .get_sector_count = host_disk_get_sector_count,
};

MD_NO_STORAGE(host_disk);

int host_disk_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    const char *path = getenv("NODEFLIGHT_FAULT_DISK");
    const char *writes = getenv("NODEFLIGHT_FAULT_DISK_WRITES");

    if (name == NULL || path == NULL || host_disk_fd >= 0) {
        cf_error("No name, no file, or second disk");
        return -1;
    }
    host_disk_writes_left = (writes != NULL) ? strtol(writes, NULL, 10) : 0;
    host_disk_fd = open(path, O_RDWR | O_CLOEXEC);
    if (host_disk_fd < 0) {
        cf_error("Cannot open disk, errno %d", errno);
        return -1;
    }
    return disk_access_register(&host_disk_driver, name, NULL);
}
