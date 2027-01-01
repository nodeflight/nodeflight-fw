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

/*
 * Files and directories on the disks, by a path `/<disk>/<path>`. Only this file and core/disk_access.c use FatFs.
 *
 * All functions but the two that allocate access the disk and wait for it, also while another task opens, closes or
 * removes a file of any disk. No task of a schedule or above it calls them.
 *
 * A file that is open for writing is refused with FILE_BUSY to everyone who would replace, append to, remove or rename
 * it: by any task, and under any name of the file.
 */

/* The numbers are in the log: docs/configuration.md lists them */
typedef enum file_status_e {
    FILE_OK = 0,
    /* No such file, directory or disk */
    FILE_NOT_FOUND = 1,
    FILE_EXISTS = 2,
    /* A directory where a file is needed or the reverse, a directory that is not empty, or a removal of a read-only file */
    FILE_DENIED = 3,
    /* No space on the disk or in its root directory, or a file of the largest size */
    FILE_FULL = 4,
    /* The file is open for writing, or another task had the disk for too long */
    FILE_BUSY = 5,
    /* The USB host has the disk */
    FILE_EXPORTED = 6,
    /* A write to a read-only disk or file */
    FILE_READ_ONLY = 7,
    /* The path, or a position after the end of the file */
    FILE_INVALID = 8,
    FILE_NO_FILE_SYSTEM = 9,
    /* No card */
    FILE_NOT_READY = 10,
    /* The disk was exported, or its card exchanged, since the open */
    FILE_STALE = 11,
    FILE_IO = 12
} file_status_t;

typedef enum file_mode_e {
    FILE_MODE_READ = 0,
    /* The modes below write, and read too. A new file only */
    FILE_MODE_CREATE,
    /* A new file, or an existing one without its content */
    FILE_MODE_REPLACE,
    /* An existing file, from its end on */
    FILE_MODE_APPEND
} file_mode_t;

typedef enum file_state_e {
    FILE_CLOSED = 0,
    FILE_OPEN_READ,
    FILE_OPEN_WRITE
} file_state_t;

/* A file, open or closed, and a directory. Each is allocated during the load and used again for every open */
typedef struct file_s file_t;
typedef struct file_dir_s file_dir_t;

typedef struct file_info_s {
    enum {
        FILE_TYPE_FILE = 0,
        FILE_TYPE_DIR
    } type;
    /* Also if the disk is */
    bool read_only;
    union {
        struct {
            /* UINT32_MAX for a larger file */
            uint32_t size;
        } file;
    } u;
} file_info_t;

/**
 * Prepares the files; before the first task that opens one
 */
void file_init(void);

/**
 * Allocates a closed file; during the load only
 *
 * @return NULL after reporting it as rtos_alloc()
 */
file_t *file_alloc(void);

/**
 * Allocates a directory, as file_alloc()
 */
file_dir_t *file_dir_alloc(void);

/**
 * Opens a closed file, which stays closed after a failure
 *
 * Holds the disk until file_close(), so the disk is not exported meanwhile.
 */
file_status_t file_open(
    file_t *file,
    const char *path,
    file_mode_t mode);

/**
 * Closes an open file, also when it returns an error. Everything is on the disk after FILE_OK
 */
file_status_t file_close(file_t *file);

file_state_t file_get_state(const file_t *file);

/* The functions below need an open file */

/**
 * @param done  bytes read: less than size at the end of the file only
 */
file_status_t file_read(
    file_t *file,
    void *dst,
    uint32_t size,
    uint32_t *done);

/**
 * Writes all bytes, or returns an error: FILE_FULL can leave a part of them in the file
 */
file_status_t file_write(
    file_t *file,
    const void *src,
    uint32_t size);

/**
 * Sets the position of the next read or write, at most the end of the file
 */
file_status_t file_seek(
    file_t *file,
    uint32_t offset);

file_status_t file_sync(file_t *file);

/**
 * Returns the size in bytes, UINT32_MAX for a larger file
 */
uint32_t file_get_size(const file_t *file);

/**
 * Opens a directory before its first entry. It needs no close, and does not hold the disk
 */
file_status_t file_dir_open(
    file_dir_t *dir,
    const char *path);

/**
 * Reads the next entry
 *
 * @param name  size bytes for the name with its terminator: a longer name is cut, and it is empty after the last
 *              entry, which leaves info as it is
 * @return FILE_STALE if the disk was exported since the open, or the open failed
 */
file_status_t file_dir_read(
    file_dir_t *dir,
    char *name,
    uint32_t size,
    file_info_t *info);

/**
 * Describes a file or a directory; a disk alone, `/<disk>`, is a directory
 */
file_status_t file_get_info(
    const char *path,
    file_info_t *info);

file_status_t file_make_dir(const char *path);

/**
 * Removes a file or an empty directory
 */
file_status_t file_remove(const char *path);

/**
 * Renames a file or a directory within its disk. Another disk in `to` gives FILE_DENIED
 *
 * @param replace  true to remove an existing file `to`. An existing directory `to` still gives FILE_EXISTS
 */
file_status_t file_rename(
    const char *from,
    const char *to,
    bool replace);
