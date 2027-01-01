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
 * FatFs without FF_FS_LOCK lets a second user remove, rename or truncate a file that is open for writing, which damages
 * the file system. So every open, close, removal and rename takes file_mutex, and looks for the file among those that
 * are open for writing.
 *
 * Paths do not tell whether two files are the same: FatFs finds a file in any case, and by its 8.3 name. The look opens
 * the path with a closed file_t of any user and compares the directory entries. file_mutex keeps that file_t closed for
 * its owner. Without a closed file_t, the answer is FILE_BUSY.
 *
 * Lock order: file_mutex, then the mutex that FatFs has on a volume. No code takes file_mutex while it holds the mutex
 * of a volume: disk_access_export() takes only the latter. A schedule never waits for file_mutex, so a task that holds
 * it is not raised to the priority of a schedule (sc_remove_tap()).
 */

#include "core/file.h"

#include "core/disk_access.h"
#include "integration/rtos.h"

#include "ff.h"

#include <stddef.h>
#include <string.h>

struct file_s {
    /* Of file_files */
    file_t *next;
    /* Written with file_mutex held */
    file_state_t state;
    /* Held, in the states OPEN */
    const disk_access_t *dacc;
    /* In the state CLOSED, for the look at a file by its path */
    FIL fil;
};

struct file_dir_s {
    DIR dir;
};

static rtos_core_mutex_t file_mutex;

/* Every file_t. Grows during the load only */
static file_t *file_files;

/* Used with file_mutex held. It has room for the longest name: 300 bytes that no stack and no directory holds */
static FILINFO file_entry;

/* FR_NOT_READY depends on the owner of the disk, and FR_DENIED on the operation */
static const uint8_t file_statuses[] = {
    [FR_OK] = FILE_OK,
    [FR_DISK_ERR] = FILE_IO,
    [FR_INT_ERR] = FILE_IO,
    [FR_NOT_READY] = FILE_NOT_READY,
    [FR_NO_FILE] = FILE_NOT_FOUND,
    [FR_NO_PATH] = FILE_NOT_FOUND,
    [FR_INVALID_NAME] = FILE_INVALID,
    [FR_DENIED] = FILE_DENIED,
    [FR_EXIST] = FILE_EXISTS,
    [FR_INVALID_OBJECT] = FILE_STALE,
    [FR_WRITE_PROTECTED] = FILE_READ_ONLY,
    [FR_INVALID_DRIVE] = FILE_NOT_FOUND,
    [FR_NOT_ENABLED] = FILE_IO,
    [FR_NO_FILESYSTEM] = FILE_NO_FILE_SYSTEM,
    [FR_MKFS_ABORTED] = FILE_IO,
    [FR_TIMEOUT] = FILE_BUSY,
    [FR_LOCKED] = FILE_BUSY,
    [FR_NOT_ENOUGH_CORE] = FILE_IO,
    [FR_TOO_MANY_OPEN_FILES] = FILE_BUSY,
    [FR_INVALID_PARAMETER] = FILE_INVALID,
};

_Static_assert(
    sizeof(file_statuses) == FR_INVALID_PARAMETER + 1,
    "FatFs result without a status");

static file_status_t file_from_fat(
    FRESULT res)
{
    return (file_status_t) file_statuses[res];
}

/**
 * Returns the status of a call with a path on dacc: FatFs reports a disk that the USB host has as not ready
 */
static file_status_t file_from_path(
    const disk_access_t *dacc,
    FRESULT res)
{
    if (res == FR_NOT_READY && disk_access_get_owner(dacc) == DISK_ACCESS_OWNER_HOST) {
        return FILE_EXPORTED;
    }
    return file_from_fat(res);
}

/**
 * Returns the status of a call that creates an entry, where FatFs reports missing space as denied
 */
static file_status_t file_from_create(
    const disk_access_t *dacc,
    FRESULT res)
{
    return (res == FR_DENIED) ? FILE_FULL : file_from_path(dacc, res);
}

static void file_lock(
    void)
{
    rtos_core_mutex_take(&file_mutex, RTOS_WAIT_FOREVER);
}

static void file_unlock(
    void)
{
    rtos_core_mutex_give(&file_mutex);
}

void file_init(
    void)
{
    rtos_core_mutex_init(&file_mutex);
    file_files = NULL;
}

file_t *file_alloc(
    void)
{
    file_t *file;

    if (rtos_alloc((void **) &file, sizeof(*file)) < 0) {
        return NULL;
    }
    file_lock();
    file->next = file_files;
    file_files = file;
    file_unlock();
    return file;
}

file_dir_t *file_dir_alloc(
    void)
{
    file_dir_t *dir;

    return (rtos_alloc((void **) &dir, sizeof(*dir)) < 0) ? NULL : dir;
}

static uint32_t file_to_size(
    FSIZE_t size)
{
    return (size > UINT32_MAX) ? UINT32_MAX : (uint32_t) size;
}

static void file_fill_info(
    file_info_t *info,
    const FILINFO *fno,
    const disk_access_t *dacc)
{
    info->read_only = disk_access_is_read_only(dacc) || (fno->fattrib & AM_RDO) != 0;
    if ((fno->fattrib & AM_DIR) != 0) {
        info->type = FILE_TYPE_DIR;
    } else {
        info->type = FILE_TYPE_FILE;
        info->u.file.size = file_to_size(fno->fsize);
    }
}

/**
 * Describes what is at path, with file_mutex held
 */
static file_status_t file_stat(
    const disk_access_t *dacc,
    const char *path,
    file_info_t *info)
{
    FRESULT res = FR_OK;

    if (strchr(&path[1], '/') == NULL) {
        /* f_stat() rejects the root of a volume */
        file_entry.fattrib = AM_DIR;
    } else {
        res = f_stat(path, &file_entry);
    }
    if (res == FR_OK) {
        file_fill_info(info, &file_entry, dacc);
    }
    return file_from_path(dacc, res);
}

file_status_t file_get_info(
    const char *path,
    file_info_t *info)
{
    const disk_access_t *dacc = disk_access_get_by_path(path);
    file_status_t status;

    if (dacc == NULL) {
        return FILE_NOT_FOUND;
    }
    file_lock();
    status = file_stat(dacc, path, info);
    file_unlock();
    return status;
}

/**
 * Returns true if both are open on the same directory entry
 *
 * The mount ID differs for a file that was open when its card was exchanged; FatFs refuses its writes. The fields
 * compared stay as f_open() sets them until the close.
 */
static bool file_is_same(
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
 * Returns FILE_BUSY if the file of path is open for writing, FILE_OK if not, also for a directory or nothing at path,
 * or an error; with file_mutex held
 */
static file_status_t file_check_writers(
    const disk_access_t *dacc,
    const char *path)
{
    const file_t *file;
    file_t *closed = file_files;
    FRESULT res;

    while (closed != NULL && closed->state != FILE_CLOSED) {
        closed = closed->next;
    }
    if (closed == NULL) {
        return FILE_BUSY;
    }
    res = f_open(&closed->fil, path, FA_READ);
    if (res == FR_NO_FILE) {
        return FILE_OK;
    }
    if (res != FR_OK) {
        return file_from_path(dacc, res);
    }
    /* No f_close(): it does nothing for a file open for reading */
    for (file = file_files; file != NULL; file = file->next) {
        if (file->state == FILE_OPEN_WRITE && file_is_same(&file->fil, &closed->fil)) {
            return FILE_BUSY;
        }
    }
    return FILE_OK;
}

/**
 * Checks what is at path before an open; with file_mutex held
 */
static file_status_t file_check_open(
    const disk_access_t *dacc,
    const char *path,
    file_mode_t mode)
{
    file_info_t info;
    file_status_t status;

    if (mode == FILE_MODE_CREATE) {
        /* f_open() changes no existing file */
        return FILE_OK;
    }
    /* f_open() tells neither a directory nor a read-only file from other errors */
    status = file_stat(dacc, path, &info);
    if (status == FILE_NOT_FOUND && mode == FILE_MODE_REPLACE) {
        return FILE_OK;
    }
    if (status != FILE_OK) {
        return status;
    }
    if (info.type == FILE_TYPE_DIR) {
        return FILE_DENIED;
    }
    if (mode == FILE_MODE_READ) {
        return FILE_OK;
    }
    return info.read_only ? FILE_READ_ONLY : file_check_writers(dacc, path);
}

file_status_t file_open(
    file_t *file,
    const char *path,
    file_mode_t mode)
{
    static const BYTE flags[] = {
        [FILE_MODE_READ] = FA_READ,
        [FILE_MODE_CREATE] = FA_READ | FA_WRITE | FA_CREATE_NEW,
        [FILE_MODE_REPLACE] = FA_READ | FA_WRITE | FA_CREATE_ALWAYS,
        [FILE_MODE_APPEND] = FA_READ | FA_WRITE | FA_OPEN_APPEND,
    };
    const disk_access_t *dacc = disk_access_get_by_path(path);
    file_status_t status;

    RTOS_ASSERT(file->state == FILE_CLOSED);
    if (dacc == NULL) {
        return FILE_NOT_FOUND;
    }
    /* Before f_open(), so that an export never invalidates the open file */
    if (!disk_access_hold(dacc)) {
        return FILE_EXPORTED;
    }
    file_lock();
    status = file_check_open(dacc, path, mode);
    if (status == FILE_OK) {
        status = file_from_create(dacc, f_open(&file->fil, path, flags[mode]));
    }
    if (status == FILE_OK) {
        file->dacc = dacc;
        file->state = (mode == FILE_MODE_READ) ? FILE_OPEN_READ : FILE_OPEN_WRITE;
    }
    file_unlock();
    if (status != FILE_OK) {
        disk_access_release(dacc);
    }
    return status;
}

/**
 * Returns the object of FatFs of an open file: that of a closed one can be open on a file of another user
 */
static FIL *file_get_fil(
    file_t *file)
{
    RTOS_ASSERT(file->state != FILE_CLOSED);
    return &file->fil;
}

file_status_t file_close(
    file_t *file)
{
    FRESULT res;

    file_lock();
    res = f_close(file_get_fil(file));
    file->state = FILE_CLOSED;
    file_unlock();
    disk_access_release(file->dacc);
    return file_from_fat(res);
}

file_state_t file_get_state(
    const file_t *file)
{
    return file->state;
}

file_status_t file_read(
    file_t *file,
    void *dst,
    uint32_t size,
    uint32_t *done)
{
    UINT len = 0;
    FRESULT res = f_read(file_get_fil(file), dst, size, &len);

    *done = len;
    return file_from_fat(res);
}

file_status_t file_write(
    file_t *file,
    const void *src,
    uint32_t size)
{
    UINT len = 0;
    FRESULT res = f_write(file_get_fil(file), src, size, &len);

    return (res == FR_OK && len != size) ? FILE_FULL : file_from_fat(res);
}

file_status_t file_seek(
    file_t *file,
    uint32_t offset)
{
    FIL *fil = file_get_fil(file);

    /* f_lseek() extends a file that is open for writing */
    return (offset > f_size(fil)) ? FILE_INVALID : file_from_fat(f_lseek(fil, offset));
}

file_status_t file_sync(
    file_t *file)
{
    return file_from_fat(f_sync(file_get_fil(file)));
}

uint32_t file_get_size(
    const file_t *file)
{
    RTOS_ASSERT(file->state != FILE_CLOSED);
    return file_to_size(f_size(&file->fil));
}

file_status_t file_dir_open(
    file_dir_t *dir,
    const char *path)
{
    const disk_access_t *dacc = disk_access_get_by_path(path);
    file_info_t info;
    FRESULT res;

    if (dacc == NULL) {
        return FILE_NOT_FOUND;
    }
    res = f_opendir(&dir->dir, path);
    if (res == FR_NO_PATH && file_get_info(path, &info) == FILE_OK) {
        /* A file */
        return FILE_DENIED;
    }
    return file_from_path(dacc, res);
}

file_status_t file_dir_read(
    file_dir_t *dir,
    char *name,
    uint32_t size,
    file_info_t *info)
{
    FRESULT res;

    name[0] = '\0';
    file_lock();
    res = f_readdir(&dir->dir, &file_entry);
    if (res == FR_OK && file_entry.fname[0] != '\0') {
        strncat(name, file_entry.fname, size - 1);
        file_fill_info(info, &file_entry, disk_access_get_by_index(dir->dir.obj.fs->pdrv));
    }
    file_unlock();
    return file_from_fat(res);
}

file_status_t file_make_dir(
    const char *path)
{
    const disk_access_t *dacc = disk_access_get_by_path(path);

    return (dacc == NULL) ? FILE_NOT_FOUND : file_from_create(dacc, f_mkdir(path));
}

/**
 * Removes the entry of path unless it is a file open for writing; with file_mutex held
 */
static file_status_t file_unlink(
    const disk_access_t *dacc,
    const char *path)
{
    file_status_t status = file_check_writers(dacc, path);

    return (status == FILE_OK) ? file_from_path(dacc, f_unlink(path)) : status;
}

file_status_t file_remove(
    const char *path)
{
    const disk_access_t *dacc = disk_access_get_by_path(path);
    file_status_t status;

    if (dacc == NULL) {
        return FILE_NOT_FOUND;
    }
    file_lock();
    status = file_unlink(dacc, path);
    file_unlock();
    return status;
}

/**
 * Removes the file `to` and renames `from` to it; with file_mutex held
 */
static file_status_t file_replace(
    const disk_access_t *dacc,
    const char *from,
    const char *to)
{
    file_info_t info;
    file_status_t status = file_stat(dacc, to, &info);

    if (status == FILE_OK && info.type == FILE_TYPE_DIR) {
        return FILE_EXISTS;
    }
    if (status == FILE_OK) {
        status = file_unlink(dacc, to);
    }
    return (status == FILE_OK) ? file_from_create(dacc, f_rename(from, to)) : status;
}

file_status_t file_rename(
    const char *from,
    const char *to,
    bool replace)
{
    const disk_access_t *dacc = disk_access_get_by_path(from);
    file_status_t status;

    if (dacc == NULL) {
        return FILE_NOT_FOUND;
    }
    /* f_rename() takes the disk of `from` for both */
    if (disk_access_get_by_path(to) != dacc) {
        return FILE_DENIED;
    }
    /* No export between the removal of `to` and the rename */
    if (!disk_access_hold(dacc)) {
        return FILE_EXPORTED;
    }
    file_lock();
    status = file_check_writers(dacc, from);
    if (status == FILE_OK) {
        status = file_from_create(dacc, f_rename(from, to));
    }
    /* f_rename() onto the same file, in other case, never gives FR_EXIST */
    if (status == FILE_EXISTS && replace) {
        status = file_replace(dacc, from, to);
    }
    file_unlock();
    disk_access_release(dacc);
    return status;
}
