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
 * host_disk - a writable disk on a file of the host, for the tests of the target `fault`
 *
 *   mod ext host_disk
 */

#include "core/config.h"
#include "core/disk_access.h"
#include "core/module.h"
#include "integration/rtos.h"
#include "lib/strops.h"
#include "platform/native/fault/host_disk_md.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define HOST_DISK_SECTOR 512

/* One disk per process */
static int host_disk_fd = -1;

static DSTATUS host_disk_status(
    void *storage)
{
    return 0;
}

/* A signal, such as the tick of FreeRTOS, does not interrupt the access to a regular file */
static DRESULT host_disk_read(
    void *storage,
    BYTE *buff,
    LBA_t sector,
    UINT count)
{
    size_t size = (size_t) count * HOST_DISK_SECTOR;

    return pread(host_disk_fd, buff, size, (off_t) sector * HOST_DISK_SECTOR) == (ssize_t) size ? RES_OK : RES_ERROR;
}

static DRESULT host_disk_write(
    void *storage,
    const BYTE *buff,
    LBA_t sector,
    UINT count)
{
    size_t size = (size_t) count * HOST_DISK_SECTOR;

    return pwrite(host_disk_fd, buff, size, (off_t) sector * HOST_DISK_SECTOR) == (ssize_t) size ? RES_OK : RES_ERROR;
}

static DRESULT host_disk_ioctl(
    void *storage,
    BYTE cmd,
    void *buff)
{
    struct stat st;

    switch (cmd) {
    case CTRL_SYNC:
        return RES_OK;
    case GET_SECTOR_COUNT:
        if (fstat(host_disk_fd, &st) != 0) {
            return RES_ERROR;
        }
        *(LBA_t *) buff = (LBA_t) (st.st_size / HOST_DISK_SECTOR);
        return RES_OK;
    default:
        return RES_PARERR;
    }
}

MD_STORAGE(host_disk, disk_access_t);

int host_disk_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    const char *path = getenv("NODEFLIGHT_FAULT_DISK");
    disk_access_t *dacc = storage;

    if (name == NULL || path == NULL || host_disk_fd >= 0) {
        cf_error("No name, no file, or second disk");
        return -1;
    }
    dacc->name = strops_dup(name);
    dacc->initialize = host_disk_status;
    dacc->status = host_disk_status;
    dacc->read = host_disk_read;
    dacc->write = host_disk_write;
    dacc->ioctl = host_disk_ioctl;

    host_disk_fd = open(path, O_RDWR | O_CLOEXEC);
    if (host_disk_fd < 0) {
        cf_error("Cannot open disk, errno %d", errno);
        return -1;
    }
    return disk_access_register(dacc);
}
