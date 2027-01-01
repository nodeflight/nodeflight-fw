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

/* A registered disk; only disk_access.c knows its content */
typedef struct disk_access_s disk_access_t;

/* The sectors of every disk, in bytes */
#define DISK_ACCESS_SECTOR_SIZE 512

/**
 * What the driver of a disk gives: one constant table per driver. storage is that of disk_access_register()
 *
 * The functions may wait for the disk, and run in any task but those of the schedules, also at the same time. Those
 * that return int return 0, or -1 for a failure.
 */
typedef struct disk_driver_s {
    bool read_only;

    int (*initialize)(void *storage);

    /* false before the first initialization, and without a medium: the next access of FatFs initializes the disk */
    bool (*is_ready)(void *storage);

    int (*read)(
        void *storage,
        uint8_t *dst,
        uint32_t sector,
        uint32_t count);

    /* Never called for a read-only disk */
    int (*write)(
        void *storage,
        const uint8_t *src,
        uint32_t sector,
        uint32_t count);

    /* Waits until everything written is on the medium */
    int (*sync)(void *storage);

    /* The size of the disk in sectors */
    int (*get_sector_count)(
        void *storage,
        uint32_t *count);
} disk_driver_t;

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

void disk_access_init(void);

/**
 * Registers a disk, which FatFs mounts as /<name> at its first access. Only the loader calls it
 *
 * @param name     kept, not copied
 * @param storage  for the functions of the driver
 * @return 0, or -1 after reporting a used name, too many disks or too little memory
 */
int disk_access_register(
    const disk_driver_t *driver,
    const char *name,
    void *storage);

/**
 * Finds a registered disk
 *
 * @param name  Name of the disk, as the volume name without the slash
 *
 * @return the disk, or NULL if no disk has that name
 */
disk_access_t *disk_access_get(const char *name);

/**
 * Finds the disk of a path `/<disk>` or `/<disk>/...`, its name without case, as FatFs does
 *
 * @return the disk, or NULL if no disk has that name or path does not start with /
 */
disk_access_t *disk_access_get_by_path(const char *path);

/**
 * Returns the registered disk at index, from 0 in the order of registration, or NULL at or after the last one
 */
disk_access_t *disk_access_get_by_index(uint16_t index);

const char *disk_access_get_name(const disk_access_t *dacc);

/**
 * Returns true for a disk that cannot be written
 */
bool disk_access_is_read_only(const disk_access_t *dacc);

/**
 * Marks a disk as exportable to the USB host, by the function that exports it
 *
 * Called from the task that loads the configuration, before the host can ask for the disk.
 */
void disk_access_allow_export(const disk_access_t *dacc);

/**
 * Returns the owner of a disk; any task
 */
disk_access_owner_t disk_access_get_owner(const disk_access_t *dacc);

/**
 * Holds a disk for the target, for an open file (core/file.h)
 *
 * A held disk is not exported. Each successful hold needs a disk_access_release().
 *
 * @return true if held, false while the host owns the disk
 */
bool disk_access_hold(const disk_access_t *dacc);

/**
 * Ends a hold of disk_access_hold()
 */
void disk_access_release(const disk_access_t *dacc);

/**
 * Hands a disk to the USB host
 *
 * Waits for a FatFs call on the disk to end, flushes the disk and unmounts its volume on the target, so that FatFs
 * keeps nothing of it; the volume mounts again at its first access after the disk returns. Exporting a disk that the
 * host owns only initializes it if it is not ready, such as after a change of the card. Called from a task of the
 * target, never from the USB task.
 */
disk_access_export_t disk_access_export(const disk_access_t *dacc);

/**
 * Hands a disk back to the target; does nothing for a disk that the target owns
 *
 * Called from the USB task only, between the commands of the host, so that no access of the host runs.
 */
void disk_access_reclaim(const disk_access_t *dacc);

/*
 * The sectors of a disk, past FatFs. Only the function that exports the disk uses these, while the host owns it: it
 * checks the owner before each call. They return as the functions of the driver.
 */

bool disk_access_is_ready(const disk_access_t *dacc);

int disk_access_read(
    const disk_access_t *dacc,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count);

int disk_access_write(
    const disk_access_t *dacc,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count);

int disk_access_get_sector_count(
    const disk_access_t *dacc,
    uint32_t *count);
