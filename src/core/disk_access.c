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

#include "disk_access.h"

#include "core/config.h"
#include "ff.h"
#include "diskio.h"
#include "integration/rtos.h"
#include "lib/strops.h"

#include <stddef.h>

#define DEBUG 0

#if DEBUG
#include "core/log.h"
#define PRINTLN(...) log_println(__VA_ARGS__)
#else
#define PRINTLN(...) \
    do {             \
    } while (0)
#endif

/*
 * Handover of a disk between FatFs on the target and the USB host
 *
 * The owner of a volume changes in two places only:
 * - target to host in disk_access_export(), in a task of the target, with the FatFs mutex of the volume taken and
 *   the holds at 0 in the same critical section that stores HOST;
 * - host to target in disk_access_reclaim(), in the USB task.
 *
 * Invariants:
 * - No FatFs call on a volume runs while the host owns it, and none that started before the export is still running:
 *   the export takes the FatFs mutex of the volume, which FatFs holds for each call, and the diskio functions below
 *   refuse every access while the host owns the disk. A call that starts during the ownership of the host fails with
 *   FR_NOT_READY, and leaves nothing mounted.
 * - FatFs keeps nothing of a volume across a handover: the export unmounts it, which invalidates the FATFS window
 *   and every FIL and DIR of the volume, and FatFs mounts it again at its next access after the reclaim. An export
 *   needs holds at 0, so no open file is invalidated with data in its buffer. f_close(), f_sync() and the calls that
 *   change a directory write the FATFS window back before they return, and the diskio writes complete before they
 *   return, so the blocks of the disk are complete before the host can read them.
 * - holds is 0 while the host owns the disk: a hold fails then, and the export needs holds at 0. holds and the
 *   change to HOST are written in critical sections, so a hold and an export never both succeed.
 * - The host accesses the disk only while it owns it, from the USB task, which also runs the reclaim: an access of
 *   the host is never running at the reclaim, and none starts after it (usb_msc checks the owner per command).
 */

struct disk_access_s {
    const char *name;
    const disk_driver_t *driver;
    /* Of the driver */
    void *storage;

    /* disk_access_owner_t; read without a lock by the diskio functions and the USB task */
    rtos_atomic_u32_t owner;

    /* Holds of the target, from disk_access_hold(); written in a critical section */
    uint16_t holds;

    bool exportable;

    FATFS fs;
};

_Static_assert(
    FF_MIN_SS == DISK_ACCESS_SECTOR_SIZE && FF_MAX_SS == DISK_ACCESS_SECTOR_SIZE,
    "Sector size of FatFs");

/* By the volume number of FatFs, in the order of registration */
static disk_access_t *disk_access_vols[FF_VOLUMES];
static int disks_mounted = 0;

/* Mount names */
const static char volume_str_not_mounted[] = "not_mounted";
const char *VolumeStr[FF_VOLUMES];

void disk_access_init(
    void)
{
    int i;
    disks_mounted = 0;
    for (i = 0; i < FF_VOLUMES; i++) {
        disk_access_vols[i] = NULL;
        VolumeStr[i] = volume_str_not_mounted;
    }
}

/**
 * Writes the drive id of FatFs, "<vol>:", for the volume vol
 */
static void disk_access_drive_id(
    char id[3],
    int vol)
{
    id[0] = (char) ('0' + vol);
    id[1] = ':';
    id[2] = '\0';
}

/**
 * Compares a name with the one at the start of text, which ends at a / or the end; with ASCII case folding, as FatFs
 * matches a volume name
 */
static bool disk_access_name_equal(
    const char *name,
    const char *text)
{
    char ca;
    char cb;

    do {
        ca = *name++;
        cb = *text++;
        if (cb == '/') {
            cb = '\0';
        }
        if (ca >= 'a' && ca <= 'z') {
            ca -= 'a' - 'A';
        }
        if (cb >= 'a' && cb <= 'z') {
            cb -= 'a' - 'A';
        }
    } while (ca == cb && ca != '\0');
    return ca == cb;
}

/**
 * Finds a disk by the name that text starts with
 */
static disk_access_t *disk_access_find(
    const char *text)
{
    int i;
    for (i = 0; i < disks_mounted; i++) {
        if (disk_access_name_equal(disk_access_vols[i]->name, text)) {
            return disk_access_vols[i];
        }
    }
    return NULL;
}

int disk_access_register(
    const disk_driver_t *driver,
    const char *name,
    void *storage)
{
    disk_access_t *dacc;
    char id[3];

    if (disk_access_find(name) != NULL) {
        cf_error("Dup disk %s", name);
        return -1;
    }
    if (disks_mounted >= FF_VOLUMES) {
        cf_error("Disks >%d", FF_VOLUMES);
        return -1;
    }
    if (rtos_alloc((void **) &dacc, sizeof(*dacc)) < 0) {
        return -1;
    }
    dacc->name = name;
    dacc->driver = driver;
    dacc->storage = storage;

    /* Mounts at the first access. Creates the mutex of the volume, so before the other tasks can find the disk */
    disk_access_drive_id(id, disks_mounted);
    if (FR_OK != f_mount(&dacc->fs, id, 0)) {
        return -1;
    }
    disk_access_vols[disks_mounted] = dacc;
    /* FatFs finds the disk by this name */
    rtos_compiler_barrier();
    VolumeStr[disks_mounted] = name;
    disks_mounted++;
    return 0;
}

disk_access_t *disk_access_get(
    const char *name)
{
    int i;
    for (i = 0; i < disks_mounted; i++) {
        if (strops_cmp(name, disk_access_vols[i]->name) == 0) {
            return disk_access_vols[i];
        }
    }
    return NULL;
}

disk_access_t *disk_access_get_by_path(
    const char *path)
{
    return (path[0] == '/') ? disk_access_find(&path[1]) : NULL;
}

disk_access_t *disk_access_get_by_index(
    uint16_t index)
{
    return (index < disks_mounted) ? disk_access_vols[index] : NULL;
}

const char *disk_access_get_name(
    const disk_access_t *dacc)
{
    return dacc->name;
}

bool disk_access_is_read_only(
    const disk_access_t *dacc)
{
    return dacc->driver->read_only;
}

/**
 * Returns the volume number of a registered disk
 *
 * Not inlined: -O3 would unroll the search into each function of the owner.
 */
static __attribute__((noinline)) int disk_access_vol_num(
    const disk_access_t *dacc)
{
    int i;
    for (i = 0; i < disks_mounted && disk_access_vols[i] != dacc; i++) {
    }
    RTOS_ASSERT(i < disks_mounted);
    return i;
}

/**
 * Returns the disk for a change of its owner state: the callers hold it as const, since they cannot change it
 */
static disk_access_t *disk_access_get_mutable(
    const disk_access_t *dacc)
{
    return disk_access_vols[disk_access_vol_num(dacc)];
}

static bool disk_access_is_host(
    const disk_access_t *dacc)
{
    return rtos_atomic_u32_load(&dacc->owner) == DISK_ACCESS_OWNER_HOST;
}

void disk_access_allow_export(
    const disk_access_t *dacc)
{
    disk_access_get_mutable(dacc)->exportable = true;
}

disk_access_owner_t disk_access_get_owner(
    const disk_access_t *dacc)
{
    return (disk_access_owner_t) rtos_atomic_u32_load(&dacc->owner);
}

bool disk_access_hold(
    const disk_access_t *dacc)
{
    disk_access_t *v = disk_access_get_mutable(dacc);
    bool held;

    rtos_critical_enter();
    held = rtos_atomic_u32_load(&v->owner) != DISK_ACCESS_OWNER_HOST;
    if (held) {
        v->holds++;
    }
    rtos_critical_exit();
    return held;
}

void disk_access_release(
    const disk_access_t *dacc)
{
    disk_access_t *v = disk_access_get_mutable(dacc);

    rtos_critical_enter();
    RTOS_ASSERT(v->holds > 0);
    v->holds--;
    rtos_critical_exit();
}

disk_access_export_t disk_access_export(
    const disk_access_t *dacc)
{
    int vol = disk_access_vol_num(dacc);
    disk_access_t *v = disk_access_vols[vol];
    disk_access_export_t res = DISK_ACCESS_EXPORT_OK;
    bool handed = false;
    char id[3];

    if (!v->exportable) {
        return DISK_ACCESS_EXPORT_NOT_EXPORTABLE;
    }
    if (!ff_mutex_take(vol)) {
        return DISK_ACCESS_EXPORT_BUSY;
    }

    rtos_critical_enter();
    if (rtos_atomic_u32_load(&v->owner) != DISK_ACCESS_OWNER_HOST) {
        if (v->holds > 0) {
            res = DISK_ACCESS_EXPORT_BUSY;
        } else {
            rtos_atomic_u32_store(&v->owner, DISK_ACCESS_OWNER_HOST);
            handed = true;
        }
    }
    rtos_critical_exit();

    /*
     * The host may read from here on. The flush and the unmount below touch no block of FatFs: the sync waits for a
     * write that the disk still programs, and the unmount clears the FATFS of the target only
     */
    if (handed) {
        v->driver->sync(v->storage);
        disk_access_drive_id(id, vol);
        f_mount(&v->fs, id, 0);
    }
    /* Finds a card that was inserted after the last access, also when the host has the disk already. FatFs initializes
     * no disk of the host. The driver orders this and an access of the host, which runs in the USB task */
    if (res == DISK_ACCESS_EXPORT_OK && !v->driver->is_ready(v->storage)) {
        v->driver->initialize(v->storage);
    }
    ff_mutex_give(vol);
    return res;
}

void disk_access_reclaim(
    const disk_access_t *dacc)
{
    rtos_atomic_u32_store(&disk_access_get_mutable(dacc)->owner, DISK_ACCESS_OWNER_TARGET);
}

bool disk_access_is_ready(
    const disk_access_t *dacc)
{
    return dacc->driver->is_ready(dacc->storage);
}

int disk_access_read(
    const disk_access_t *dacc,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    return dacc->driver->read(dacc->storage, dst, sector, count);
}

int disk_access_write(
    const disk_access_t *dacc,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    return dacc->driver->write(dacc->storage, src, sector, count);
}

int disk_access_get_sector_count(
    const disk_access_t *dacc,
    uint32_t *count)
{
    return dacc->driver->get_sector_count(dacc->storage, count);
}

/*
 * diskio interface for fatfs, the only place that translates between a driver and FatFs
 */

static DSTATUS disk_access_to_status(
    const disk_access_t *dacc,
    bool ready)
{
    if (!ready) {
        return STA_NOINIT | STA_NODISK;
    }
    return dacc->driver->read_only ? STA_PROTECT : 0;
}

static DRESULT disk_access_to_result(
    int res)
{
    return (res == 0) ? RES_OK : RES_ERROR;
}

DSTATUS disk_initialize(
    BYTE pdrv)
{
    const disk_access_t *dacc = disk_access_vols[pdrv];

    PRINTLN("disk_initialize(%u)", pdrv);
    if (disk_access_is_host(dacc)) {
        return STA_NOINIT;
    }
    return disk_access_to_status(dacc, dacc->driver->initialize(dacc->storage) == 0);
}

DSTATUS disk_status(
    BYTE pdrv)
{
    const disk_access_t *dacc = disk_access_vols[pdrv];

    PRINTLN("disk_status(%u)", pdrv);
    /* FatFs mounts again at its next call after STA_NOINIT, and rejects the FIL and DIR of the volume meanwhile */
    if (disk_access_is_host(dacc)) {
        return STA_NOINIT;
    }
    return disk_access_to_status(dacc, dacc->driver->is_ready(dacc->storage));
}

DRESULT disk_read(
    BYTE pdrv,
    BYTE *buff,
    LBA_t sector,
    UINT count)
{
    const disk_access_t *dacc = disk_access_vols[pdrv];

    PRINTLN("disk_read(%u, %p, %lu, %u)", pdrv, buff, sector, count);
    if (disk_access_is_host(dacc)) {
        return RES_NOTRDY;
    }
    return disk_access_to_result(dacc->driver->read(dacc->storage, buff, sector, count));
}

DRESULT disk_write(
    BYTE pdrv,
    const BYTE *buff,
    LBA_t sector,
    UINT count)
{
    const disk_access_t *dacc = disk_access_vols[pdrv];

    PRINTLN("disk_write(%u, %p, %lu, %u)", pdrv, buff, sector, count);
    if (disk_access_is_host(dacc)) {
        return RES_NOTRDY;
    }
    return disk_access_to_result(dacc->driver->write(dacc->storage, buff, sector, count));
}

DRESULT disk_ioctl(
    BYTE pdrv,
    BYTE cmd,
    void *buff)
{
    const disk_access_t *dacc = disk_access_vols[pdrv];
    uint32_t count;

    PRINTLN("disk_ioctl(%u, %u, %p)", pdrv, cmd, buff);
    if (disk_access_is_host(dacc)) {
        return RES_NOTRDY;
    }
    switch (cmd) {
    case CTRL_SYNC:
        return disk_access_to_result(dacc->driver->sync(dacc->storage));

    case GET_SECTOR_COUNT:
        if (dacc->driver->get_sector_count(dacc->storage, &count) < 0) {
            return RES_ERROR;
        }
        *(LBA_t *) buff = count;
        return RES_OK;

    default:
        /* GET_BLOCK_SIZE: f_mkfs() then takes erase blocks of one sector */
        return RES_PARERR;
    }
}
