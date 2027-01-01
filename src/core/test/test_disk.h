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
 * Support of the unit tests that load a configuration: a disk "int" of 256 KiB in RAM, formatted by f_mkfs(), with a
 * /int/boot.nfnet of the given content, and the services that cf_init() needs (log, identity, links, parameters).
 * Included by the test programs of core and of the modules; each program runs test_disk_start() in its main().
 */

#pragma once

#include "core/config.h"
#include "core/disk_access.h"
#include "core/disk_file.h"
#include "core/file.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/log.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "integration/rtos.h"

#include "ff.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_DISK_SECTORS 512

static uint8_t test_disk_data[TEST_DISK_SECTORS * FF_MAX_SS];

/* The storage of a disk is its data, TEST_DISK_SECTORS sectors */

static inline int test_disk_initialize(
    void *storage)
{
    return 0;
}

static inline bool test_disk_is_ready(
    void *storage)
{
    return true;
}

static inline int test_disk_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    if (sector + count > TEST_DISK_SECTORS) {
        return -1;
    }
    memcpy(dst, (const uint8_t *) storage + sector * FF_MAX_SS, count * FF_MAX_SS);
    return 0;
}

static inline int test_disk_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    if (sector + count > TEST_DISK_SECTORS) {
        return -1;
    }
    memcpy((uint8_t *) storage + sector * FF_MAX_SS, src, count * FF_MAX_SS);
    return 0;
}

static inline int test_disk_sync(
    void *storage)
{
    return 0;
}

static inline int test_disk_get_sector_count(
    void *storage,
    uint32_t *count)
{
    *count = TEST_DISK_SECTORS;
    return 0;
}

static const disk_driver_t test_disk_driver = {
    .read_only = false,
    .initialize = test_disk_initialize,
    .is_ready = test_disk_is_ready,
    .read = test_disk_read,
    .write = test_disk_write,
    .sync = test_disk_sync,
    .get_sector_count = test_disk_get_sector_count,
};

/**
 * Starts the log and the identity, as main_task() does, and mounts the disk
 *
 * Runs in a task of the RTOS, with sc_init() done. The storage of the driver is test_disk_data.
 */
static inline bool test_disk_start_driver(
    const disk_driver_t *driver)
{
    static BYTE work[FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_FAT};

    log_init();
    identity_init();
    disk_access_init();
    disk_file_init();
    file_init();
    return cf_begin("/int/boot.nfnet") == 0 && disk_access_register(driver, "int", test_disk_data) == 0 &&
           f_mkfs("/int", &parm, work, sizeof(work)) == FR_OK;
}

static inline bool test_disk_start(
    void)
{
    return test_disk_start_driver(&test_disk_driver);
}

/**
 * Writes a file of the disk from content, len bytes
 *
 * @return 0, or -2 if the file cannot be written
 */
static inline int test_disk_file(
    const char *path,
    const char *content,
    size_t len)
{
    FIL fil;
    UINT written;

    if (f_open(&fil, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        return -2;
    }
    if (f_write(&fil, content, (UINT) len, &written) != FR_OK || written != len) {
        f_close(&fil);
        return -2;
    }
    f_close(&fil);
    return 0;
}

/**
 * Writes /int/boot.nfnet from content, len bytes, and loads it with cf_init() as a new load, as main_task() does
 *
 * The schedules stay: sc_init() runs once, so the schedules of each load of a program need names of their own.
 *
 * @return the result of cf_init(), or -2 if the file cannot be written
 */
static inline int test_disk_load(
    const char *content,
    size_t len)
{
    if (test_disk_file("/int/boot.nfnet", content, len) < 0) {
        return -2;
    }
    lk_init();
    param_init();
    identity_init();
    return cf_init("/int/boot.nfnet");
}
