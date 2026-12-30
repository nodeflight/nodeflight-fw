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
 * The files open for writing, of every task: FatFs without FF_FS_LOCK lets a second user remove, rename or truncate
 * them, which damages the file system.
 *
 * disk_file_mutex is held across the search of the list and the FatFs calls that depend on it, so no file is opened in
 * between.
 *
 * Lock order: disk_file_mutex, then the mutex that FatFs has on a volume. No code takes disk_file_mutex while it holds
 * the mutex of a volume: disk_access_export() takes only the latter. A schedule never waits for disk_file_mutex, so a
 * task that holds it is not raised to the priority of a schedule (sc_remove_tap()).
 */

#include "core/disk_file.h"

#include "integration/rtos.h"

#include <stddef.h>

static rtos_core_mutex_t disk_file_mutex;

/* Changed with disk_file_mutex held */
static disk_file_t *disk_files;

void disk_file_init(
    void)
{
    rtos_core_mutex_init(&disk_file_mutex);
}

/**
 * Returns true if both objects are open on the same directory entry
 *
 * Paths do not tell: FatFs finds a file in any case, and by its 8.3 name. The mount ID differs for a file that was open
 * when its card was exchanged; FatFs refuses its writes. The fields compared stay as f_open() sets them until the close.
 */
static bool disk_file_is_same(
    const FIL *a,
    const FIL *b)
{
    if (a->obj.fs != b->obj.fs || a->obj.id != b->obj.id) {
        return false;
    }
    /* dir_sect and dir_ptr hold no entry on exFAT; c_scl and c_ofs are set on exFAT only */
    if (a->obj.fs->fs_type == FS_EXFAT) {
        return a->obj.c_scl == b->obj.c_scl && a->obj.c_ofs == b->obj.c_ofs;
    }
    return a->dir_sect == b->dir_sect && a->dir_ptr == b->dir_ptr;
}

/**
 * Checks path for a change, with disk_file_mutex held
 *
 * @param probe  overwritten; needs no f_close(), which only frees a lock of FF_FS_LOCK for a file open for reading
 * @return FR_OK for a file that is not open for writing, FR_LOCKED for one that is, FR_NO_FILE for a directory or
 *         nothing, or another error of f_open()
 */
static FRESULT disk_file_check(
    const char *path,
    FIL *probe)
{
    const disk_file_t *file;
    FRESULT res = f_open(probe, path, FA_READ);

    if (res == FR_OK) {
        for (file = disk_files; file != NULL; file = file->next) {
            if (disk_file_is_same(&file->fil, probe)) {
                return FR_LOCKED;
            }
        }
    }
    return res;
}

FRESULT disk_file_open(
    disk_file_t *file,
    const char *path,
    BYTE mode)
{
    FRESULT res = FR_NO_FILE;

    rtos_core_mutex_take(&disk_file_mutex, RTOS_WAIT_FOREVER);
    /* FA_CREATE_NEW never changes an existing file */
    if ((mode & FA_CREATE_NEW) == 0) {
        res = disk_file_check(path, &file->fil);
    }
    if (res == FR_OK || res == FR_NO_FILE) {
        res = f_open(&file->fil, path, mode);
        if (res == FR_OK) {
            file->next = disk_files;
            disk_files = file;
        }
    }
    rtos_core_mutex_give(&disk_file_mutex);
    return res;
}

FRESULT disk_file_close(
    disk_file_t *file)
{
    disk_file_t **link = &disk_files;
    FRESULT res;

    rtos_core_mutex_take(&disk_file_mutex, RTOS_WAIT_FOREVER);
    res = f_close(&file->fil);
    while (*link != file) {
        link = &(*link)->next;
    }
    *link = file->next;
    rtos_core_mutex_give(&disk_file_mutex);
    return res;
}

FRESULT disk_file_remove(
    const char *path,
    FIL *probe)
{
    FRESULT res;

    rtos_core_mutex_take(&disk_file_mutex, RTOS_WAIT_FOREVER);
    res = disk_file_check(path, probe);
    if (res == FR_OK || res == FR_NO_FILE) {
        res = f_unlink(path);
    }
    rtos_core_mutex_give(&disk_file_mutex);
    return res;
}

FRESULT disk_file_rename(
    const char *from,
    const char *to,
    bool replace,
    FIL *probe)
{
    FRESULT res;

    rtos_core_mutex_take(&disk_file_mutex, RTOS_WAIT_FOREVER);
    res = disk_file_check(from, probe);
    if (res == FR_OK || res == FR_NO_FILE) {
        res = f_rename(from, to);
    }
    /* f_rename() onto the same file, in other case, never gives FR_EXIST */
    if (res == FR_EXIST && replace) {
        res = disk_file_check(to, probe);
        if (res == FR_OK) {
            res = f_unlink(to);
            if (res == FR_OK) {
                res = f_rename(from, to);
            }
        } else if (res == FR_NO_FILE) {
            /* A directory */
            res = FR_EXIST;
        }
    }
    rtos_core_mutex_give(&disk_file_mutex);
    return res;
}
