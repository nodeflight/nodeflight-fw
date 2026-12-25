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

/**
 * Owner of a registered disk: who may access its blocks
 *
 * FatFs on the target accesses a disk only while the target owns it; the USB host (usb_msc) only while the host owns
 * it. Every disk starts with the target.
 */
typedef enum disk_access_owner_s {
    DISK_ACCESS_OWNER_TARGET = 0,
    DISK_ACCESS_OWNER_HOST
} disk_access_owner_t;

/**
 * Result of disk_access_export()
 */
typedef enum disk_access_export_s {
    DISK_ACCESS_EXPORT_OK = 0,
    /* No function exports the disk: disk_access_allow_export() was not called for it */
    DISK_ACCESS_EXPORT_NOT_EXPORTABLE,
    /* The target holds the disk, or a FatFs call on it did not end within FF_FS_TIMEOUT */
    DISK_ACCESS_EXPORT_BUSY
} disk_access_export_t;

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

/**
 * Marks a disk as exportable to the USB host, by the function that exports it
 *
 * Called from the task that loads the configuration, before the host can ask for the disk.
 */
void disk_access_allow_export(
    const disk_access_t *dacc);

/**
 * Returns the owner of a disk; any task
 */
disk_access_owner_t disk_access_get_owner(
    const disk_access_t *dacc);

/**
 * Holds a disk for the target, for an object of FatFs that lives across calls, such as an open file
 *
 * A held disk is not exported. Each successful hold needs a disk_access_release().
 *
 * @return true if held, false while the host owns the disk
 */
bool disk_access_hold(
    const disk_access_t *dacc);

/**
 * Ends a hold of disk_access_hold()
 */
void disk_access_release(
    const disk_access_t *dacc);

/**
 * Hands a disk to the USB host
 *
 * Waits for a FatFs call on the disk to end, flushes the disk and unmounts its volume on the target, so that FatFs
 * keeps nothing of it; the volume mounts again at its first access after the disk returns. Exporting a disk that the
 * host owns does nothing and succeeds. Called from a task of the target, never from the USB task.
 */
disk_access_export_t disk_access_export(
    const disk_access_t *dacc);

/**
 * Hands a disk back to the target; does nothing for a disk that the target owns
 *
 * Called from the USB task only, between the commands of the host, so that no access of the host runs.
 */
void disk_access_reclaim(
    const disk_access_t *dacc);
