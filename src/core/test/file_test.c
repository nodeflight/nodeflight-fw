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
 * Checks core/file.c on two disks in RAM: `int` of test_disk.h with FAT, and `ex` with exFAT, where FatFs keeps the
 * directory entry of an open file in other fields. A file open for writing is refused to the other users, in any case
 * and by its 8.3 name, and stays as it is; the close and a failed open leave nothing behind.
 */

#include "core/disk_access.h"
#include "core/file.h"
#include "core/test/test_disk.h"

#include "ff.h"

#include "greatest.h"

/* The least size of an exFAT volume is 4096 sectors */
#define FILE_TEST_EX_SECTORS 8192

static uint8_t file_test_ex_data[FILE_TEST_EX_SECTORS * FF_MAX_SS];

/* Makes the reads of `ex` fail */
static bool file_test_fail;

static int file_test_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    if (file_test_fail || sector + count > FILE_TEST_EX_SECTORS) {
        return -1;
    }
    memcpy(dst, &file_test_ex_data[sector * FF_MAX_SS], count * FF_MAX_SS);
    return 0;
}

static int file_test_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    if (sector + count > FILE_TEST_EX_SECTORS) {
        return -1;
    }
    memcpy(&file_test_ex_data[sector * FF_MAX_SS], src, count * FF_MAX_SS);
    return 0;
}

static int file_test_get_sector_count(
    void *storage,
    uint32_t *count)
{
    *count = FILE_TEST_EX_SECTORS;
    return 0;
}

/* Two files open for writing, and a closed one: the last is also the one that the look at a path needs */
static file_t *file_test_files[2];
static file_t *file_test_spare;
static file_dir_t *file_test_dir;

/**
 * Checks that the file of path holds text
 */
static enum greatest_test_res file_test_content(
    const char *path,
    const char *text)
{
    file_t *file = file_test_spare;
    char data[32];
    uint32_t len;

    ASSERT_EQ_FMT(FILE_OK, file_open(file, path, FILE_MODE_READ), "%d");
    ASSERT_EQ(FILE_OPEN_READ, file_get_state(file));
    ASSERT_EQ(strlen(text), file_get_size(file));
    ASSERT_EQ(FILE_OK, file_read(file, data, sizeof(data), &len));
    ASSERT_EQ(FILE_OK, file_close(file));
    ASSERT_EQ(strlen(text), len);
    ASSERT_MEM_EQ(text, data, len);
    PASS();
}

/**
 * Checks that every change of path, open for writing, is refused; other is another file on the disk
 */
static enum greatest_test_res file_test_refused(
    const char *path,
    const char *other)
{
    file_t *file = file_test_spare;
    char to[64];

    snprintf(to, sizeof(to), "%s.new", other);
    ASSERT_EQ_FMT(FILE_BUSY, file_remove(path), "%d");
    ASSERT_EQ_FMT(FILE_BUSY, file_rename(path, to, false), "%d");
    ASSERT_EQ_FMT(FILE_BUSY, file_rename(path, other, true), "%d");
    ASSERT_EQ_FMT(FILE_BUSY, file_rename(other, path, true), "%d");
    ASSERT_EQ_FMT(FILE_BUSY, file_open(file, path, FILE_MODE_REPLACE), "%d");
    ASSERT_EQ_FMT(FILE_BUSY, file_open(file, path, FILE_MODE_APPEND), "%d");
    /* Nothing to replace */
    ASSERT_EQ_FMT(FILE_EXISTS, file_rename(other, path, false), "%d");
    ASSERT_EQ_FMT(FILE_EXISTS, file_open(file, path, FILE_MODE_CREATE), "%d");
    ASSERT_EQ(FILE_CLOSED, file_get_state(file));
    PASS();
}

/* Two files open for writing in the directory dir, one in the directory itself and one in `sub` */
TEST file_test_protect(
    const char *dir)
{
    file_t *file_a = file_test_files[0];
    file_t *file_b = file_test_files[1];
    char sub[32];
    char a[64];
    char b[64];
    char upper[64];
    char other[64];
    FILINFO fno;

    snprintf(sub, sizeof(sub), "%s/sub", dir);
    snprintf(a, sizeof(a), "%s/first file.txt", dir);
    snprintf(b, sizeof(b), "%s/first file.txt", sub);
    snprintf(upper, sizeof(upper), "%s/SUB/FIRST File.TXT", dir);
    snprintf(other, sizeof(other), "%s/other", dir);
    ASSERT_EQ(FILE_OK, file_make_dir(sub));
    ASSERT_EQ(FILE_EXISTS, file_make_dir(sub));
    ASSERT_EQ(0, test_disk_file(other, "other", 5));
    /* a is new, b exists with data */
    ASSERT_EQ(0, test_disk_file(b, "before", 6));
    ASSERT_EQ(FILE_OK, file_open(file_a, a, FILE_MODE_CREATE));
    ASSERT_EQ(FILE_OK, file_open(file_b, b, FILE_MODE_REPLACE));
    ASSERT_EQ(FILE_OK, file_write(file_a, "one", 3));
    ASSERT_EQ(FILE_OK, file_write(file_b, "two", 3));
    /* As the recorder does; the entry stays the same */
    ASSERT_EQ(FILE_OK, file_sync(file_b));

    CHECK_CALL(file_test_refused(a, other));
    CHECK_CALL(file_test_refused(b, other));
    CHECK_CALL(file_test_refused(upper, other));
    ASSERT_EQ(FR_OK, f_stat(b, &fno));
    /* exFAT has no 8.3 names */
    if (strchr(fno.altname, '~') != NULL) {
        snprintf(upper, sizeof(upper), "%s/%s", sub, fno.altname);
        CHECK_CALL(file_test_refused(upper, other));
    } else {
        ASSERT_STR_EQ("/ex", dir);
    }
    CHECK_CALL(file_test_content(other, "other"));
    CHECK_CALL(file_test_content(b, "two"));
    ASSERT_EQ(FILE_DENIED, file_remove(sub));

    /* Each close frees its own file, also one that is not the last opened */
    ASSERT_EQ(FILE_OK, file_close(file_a));
    CHECK_CALL(file_test_content(a, "one"));
    CHECK_CALL(file_test_refused(b, other));
    ASSERT_EQ(FILE_OK, file_rename(a, other, true));
    CHECK_CALL(file_test_content(other, "one"));
    ASSERT_EQ(FILE_OK, file_write(file_b, "!", 1));
    ASSERT_EQ(FILE_OK, file_close(file_b));
    CHECK_CALL(file_test_content(b, "two!"));

    /* A directory is no target to replace */
    ASSERT_EQ(FILE_EXISTS, file_rename(b, sub, true));
    /* The same file in other case */
    snprintf(upper, sizeof(upper), "%s/FIRST File.TXT", sub);
    ASSERT_EQ(FILE_OK, file_rename(b, upper, true));
    CHECK_CALL(file_test_content(b, "two!"));
    ASSERT_EQ(FILE_OK, file_remove(b));
    ASSERT_EQ(FILE_NOT_FOUND, file_remove(b));
    ASSERT_EQ(FILE_OK, file_remove(sub));
    ASSERT_EQ(FILE_OK, file_remove(other));
    PASS();
}

/* With every file_t open, nothing can look at a path: a change is refused, and a read is not */
TEST file_test_none_closed(
    void)
{
    ASSERT_EQ(0, test_disk_file("/int/a", "a", 1));
    ASSERT_EQ(0, test_disk_file("/int/b", "b", 1));
    ASSERT_EQ(FILE_OK, file_open(file_test_files[0], "/int/b", FILE_MODE_READ));
    ASSERT_EQ(FILE_OK, file_open(file_test_files[1], "/int/b", FILE_MODE_READ));
    /* The closed one that is left is that of the open itself */
    ASSERT_EQ(FILE_OK, file_open(file_test_spare, "/int/a", FILE_MODE_APPEND));
    ASSERT_EQ(FILE_BUSY, file_remove("/int/b"));
    ASSERT_EQ(FILE_BUSY, file_rename("/int/b", "/int/c", false));
    ASSERT_EQ(FILE_OK, file_close(file_test_files[0]));
    ASSERT_EQ(FILE_BUSY, file_remove("/int/a"));
    ASSERT_EQ(FILE_OK, file_rename("/int/b", "/int/c", false));
    ASSERT_EQ(FILE_OK, file_close(file_test_files[1]));
    ASSERT_EQ(FILE_OK, file_close(file_test_spare));
    ASSERT_EQ(FILE_OK, file_remove("/int/a"));
    ASSERT_EQ(FILE_OK, file_remove("/int/c"));
    PASS();
}

TEST file_test_position(
    void)
{
    file_t *file = file_test_files[0];
    char data[8];
    uint32_t len;

    ASSERT_EQ(FILE_NOT_FOUND, file_open(file, "/int/p", FILE_MODE_APPEND));
    ASSERT_EQ(FILE_OK, file_open(file, "/int/p", FILE_MODE_REPLACE));
    ASSERT_EQ(FILE_OPEN_WRITE, file_get_state(file));
    ASSERT_EQ(FILE_OK, file_write(file, "abcd", 4));
    ASSERT_EQ(FILE_INVALID, file_seek(file, 5));
    ASSERT_EQ(4, file_get_size(file));
    ASSERT_EQ(FILE_OK, file_seek(file, 1));
    ASSERT_EQ(FILE_OK, file_write(file, "X", 1));
    ASSERT_EQ(FILE_OK, file_read(file, data, sizeof(data), &len));
    ASSERT_EQ(2, len);
    ASSERT_MEM_EQ("cd", data, 2);
    ASSERT_EQ(FILE_OK, file_read(file, data, sizeof(data), &len));
    ASSERT_EQ(0, len);
    ASSERT_EQ(FILE_OK, file_close(file));

    ASSERT_EQ(FILE_OK, file_open(file, "/int/p", FILE_MODE_APPEND));
    ASSERT_EQ(FILE_OK, file_write(file, "ef", 2));
    ASSERT_EQ(FILE_OK, file_close(file));
    CHECK_CALL(file_test_content("/int/p", "aXcdef"));

    ASSERT_EQ(FILE_OK, file_open(file, "/int/p", FILE_MODE_READ));
    ASSERT_EQ(FILE_DENIED, file_write(file, "g", 1));
    ASSERT_EQ(FILE_INVALID, file_seek(file, 7));
    ASSERT_EQ(FILE_OK, file_close(file));
    ASSERT_EQ(FILE_OK, file_remove("/int/p"));
    PASS();
}

TEST file_test_directory(
    void)
{
    char name[32];
    file_info_t info;

    ASSERT_EQ(FILE_OK, file_make_dir("/int/d"));
    ASSERT_EQ(FILE_OK, file_make_dir("/int/d/sub"));
    ASSERT_EQ(0, test_disk_file("/int/d/A long name.txt", "1234", 4));

    ASSERT_EQ(FILE_OK, file_dir_open(file_test_dir, "/INT/d"));
    ASSERT_EQ(FILE_OK, file_dir_read(file_test_dir, name, sizeof(name), &info));
    ASSERT_STR_EQ("sub", name);
    ASSERT_EQ(FILE_TYPE_DIR, info.type);
    ASSERT_EQ(FILE_OK, file_dir_read(file_test_dir, name, sizeof(name), &info));
    ASSERT_STR_EQ("A long name.txt", name);
    ASSERT_EQ(FILE_TYPE_FILE, info.type);
    ASSERT_EQ(4, info.u.file.size);
    ASSERT_FALSE(info.read_only);
    ASSERT_EQ(FILE_OK, file_dir_read(file_test_dir, name, sizeof(name), &info));
    ASSERT_STR_EQ("", name);

    /* A name without room is cut */
    ASSERT_EQ(FILE_OK, file_dir_open(file_test_dir, "/int/d"));
    ASSERT_EQ(FILE_OK, file_dir_read(file_test_dir, name, sizeof(name), &info));
    ASSERT_EQ(FILE_OK, file_dir_read(file_test_dir, name, 7, &info));
    ASSERT_STR_EQ("A long", name);

    /* A failed open leaves nothing to read */
    ASSERT_EQ(FILE_NOT_FOUND, file_dir_open(file_test_dir, "/int/none"));
    ASSERT_EQ(FILE_STALE, file_dir_read(file_test_dir, name, sizeof(name), &info));
    ASSERT_STR_EQ("", name);
    ASSERT_EQ(FILE_DENIED, file_dir_open(file_test_dir, "/int/d/A long name.txt"));

    ASSERT_EQ(FILE_OK, file_get_info("/int", &info));
    ASSERT_EQ(FILE_TYPE_DIR, info.type);
    ASSERT_EQ(FILE_DENIED, file_open(file_test_files[0], "/int", FILE_MODE_READ));
    ASSERT_EQ(FILE_DENIED, file_open(file_test_files[0], "/int/d", FILE_MODE_REPLACE));
    ASSERT_EQ(FILE_OK, file_remove("/int/d/A long name.txt"));
    ASSERT_EQ(FILE_OK, file_remove("/int/d/sub"));
    ASSERT_EQ(FILE_OK, file_remove("/int/d"));
    PASS();
}

/* No path of a registered disk */
TEST file_test_no_disk(
    const char *path)
{
    file_info_t info;

    ASSERT_EQ(FILE_NOT_FOUND, file_open(file_test_files[0], path, FILE_MODE_READ));
    ASSERT_EQ(FILE_NOT_FOUND, file_dir_open(file_test_dir, path));
    ASSERT_EQ(FILE_NOT_FOUND, file_get_info(path, &info));
    ASSERT_EQ(FILE_NOT_FOUND, file_make_dir(path));
    ASSERT_EQ(FILE_NOT_FOUND, file_remove(path));
    ASSERT_EQ(FILE_NOT_FOUND, file_rename(path, "/int/a", false));
    ASSERT_EQ(0, test_disk_file("/int/a", "a", 1));
    ASSERT_EQ(FILE_DENIED, file_rename("/int/a", path, true));
    ASSERT_EQ(FILE_DENIED, file_rename("/int/a", "/ex/a", false));
    ASSERT_EQ(FILE_OK, file_remove("/int/a"));
    PASS();
}

/* An open file keeps its disk from the export; the owner host refuses every path, and a directory is stale after it */
TEST file_test_export(
    void)
{
    const disk_access_t *dacc = disk_access_get("int");
    file_t *file = file_test_files[0];
    char name[32];
    file_info_t info;

    disk_access_allow_export(dacc);
    ASSERT_EQ(0, test_disk_file("/int/a", "a", 1));
    ASSERT_EQ(FILE_OK, file_open(file, "/int/a", FILE_MODE_READ));
    ASSERT_EQ(DISK_ACCESS_EXPORT_BUSY, disk_access_export(dacc));
    ASSERT_EQ(FILE_OK, file_close(file));
    ASSERT_EQ(FILE_NOT_FOUND, file_open(file, "/int/b", FILE_MODE_READ));
    ASSERT_EQ(FILE_OK, file_rename("/int/a", "/int/b", false));
    ASSERT_EQ(FILE_OK, file_dir_open(file_test_dir, "/int"));

    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(dacc));
    ASSERT_EQ(FILE_EXPORTED, file_open(file, "/int/b", FILE_MODE_READ));
    ASSERT_EQ(FILE_EXPORTED, file_dir_open(file_test_dir, "/int"));
    ASSERT_EQ(FILE_EXPORTED, file_get_info("/int/b", &info));
    ASSERT_EQ(FILE_EXPORTED, file_make_dir("/int/c"));
    ASSERT_EQ(FILE_EXPORTED, file_remove("/int/b"));
    ASSERT_EQ(FILE_EXPORTED, file_rename("/int/b", "/int/c", false));
    disk_access_reclaim(dacc);

    ASSERT_EQ(FILE_STALE, file_dir_read(file_test_dir, name, sizeof(name), &info));
    CHECK_CALL(file_test_content("/int/b", "a"));
    ASSERT_EQ(FILE_OK, file_remove("/int/b"));
    PASS();
}

TEST file_test_full(
    void)
{
    static uint8_t data[4096];
    file_t *file = file_test_files[0];
    file_status_t status;

    ASSERT_EQ(FILE_OK, file_open(file, "/int/fill", FILE_MODE_CREATE));
    do {
        status = file_write(file, data, sizeof(data));
    } while (status == FILE_OK);
    ASSERT_EQ_FMT(FILE_FULL, status, "%d");
    ASSERT_EQ(FILE_FULL, file_make_dir("/int/d"));
    ASSERT_EQ(FILE_OK, file_close(file));
    ASSERT_EQ(FILE_OK, file_remove("/int/fill"));
    PASS();
}

/* A failed open leaves the file closed; an error of the look changes nothing, and a failed close closes the file */
TEST file_test_failure(
    void)
{
    file_t *file = file_test_files[0];
    file_t *second = file_test_files[1];
    FIL fil;

    ASSERT_EQ(FILE_NOT_FOUND, file_open(file, "/ex/none/f", FILE_MODE_REPLACE));
    ASSERT_EQ(0, test_disk_file("/ex/f", "f", 1));
    ASSERT_EQ(FILE_EXISTS, file_open(file, "/ex/f", FILE_MODE_CREATE));
    ASSERT_EQ(FILE_OK, file_open(second, "/ex/f", FILE_MODE_APPEND));

    ASSERT_EQ(FILE_OK, file_write(second, "g", 1));
    /* A mount of the volume again, as after the exchange of a card: the open file is lost */
    ASSERT_EQ(FR_OK, f_open(&fil, "/ex/f", FA_READ));
    ASSERT_EQ(FR_OK, f_mount(fil.obj.fs, "/ex", 0));
    file_test_fail = true;
    ASSERT_EQ(FILE_IO, file_remove("/ex/f"));
    ASSERT_EQ(FILE_IO, file_rename("/ex/f", "/ex/g", true));
    file_test_fail = false;
    ASSERT_EQ(FILE_OK, file_rename("/ex/f", "/ex/g", true));
    CHECK_CALL(file_test_content("/ex/g", "f"));
    ASSERT_EQ(FILE_STALE, file_write(second, "h", 1));
    ASSERT_EQ(FILE_STALE, file_close(second));
    ASSERT_EQ(FILE_CLOSED, file_get_state(second));
    ASSERT_EQ(FILE_OK, file_remove("/ex/g"));
    PASS();
}

SUITE(file_suite)
{
    greatest_set_test_suffix("fat");
    RUN_TEST1(file_test_protect, "/int");
    greatest_set_test_suffix("exfat");
    RUN_TEST1(file_test_protect, "/ex");
    RUN_TEST(file_test_none_closed);
    RUN_TEST(file_test_position);
    RUN_TEST(file_test_directory);
    greatest_set_test_suffix("unknown");
    RUN_TEST1(file_test_no_disk, "/none/a");
    greatest_set_test_suffix("longer");
    RUN_TEST1(file_test_no_disk, "/int2");
    greatest_set_test_suffix("relative");
    RUN_TEST1(file_test_no_disk, "int/a");
    greatest_set_test_suffix("drive");
    RUN_TEST1(file_test_no_disk, "0:/a");
    RUN_TEST(file_test_export);
    RUN_TEST(file_test_full);
    RUN_TEST(file_test_failure);
}

GREATEST_MAIN_DEFS();

static bool file_test_start(
    void)
{
    static const disk_driver_t driver = {
        .read_only = false,
        .initialize = test_disk_initialize,
        .is_ready = test_disk_is_ready,
        .read = file_test_read,
        .write = file_test_write,
        .sync = test_disk_sync,
        .get_sector_count = file_test_get_sector_count,
    };
    static BYTE work[4 * FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_EXFAT};

    if (!test_disk_start()) {
        return false;
    }
    /* Again, which forgets the file of the loader: file_test_none_closed() needs every file */
    file_init();
    file_test_files[0] = file_alloc();
    file_test_files[1] = file_alloc();
    file_test_spare = file_alloc();
    file_test_dir = file_dir_alloc();
    return disk_access_register(&driver, "ex", NULL) == 0 && f_mkfs("/ex", &parm, work, sizeof(work)) == FR_OK;
}

static void file_test_task(
    void *storage)
{
    if (!file_test_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(file_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, file_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
