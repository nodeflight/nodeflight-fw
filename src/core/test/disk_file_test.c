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
 * Checks core/disk_file.c on two disks in RAM: `int` of test_disk.h with FAT, and `ex` with exFAT, where FatFs keeps
 * the directory entry of an open file in other fields. A file open for writing is refused to the other users, in any
 * case and by its 8.3 name, and stays as it is; the close and a failed open leave nothing registered.
 */

#include "core/disk_access.h"
#include "core/disk_file.h"
#include "core/test/test_disk.h"

#include "ff.h"

#include "greatest.h"

/* The least size of an exFAT volume is 4096 sectors */
#define DISK_FILE_TEST_EX_SECTORS 8192

static uint8_t disk_file_test_ex_data[DISK_FILE_TEST_EX_SECTORS * FF_MAX_SS];

/* Makes the reads of `ex` fail */
static bool disk_file_test_fail;

static DRESULT disk_file_test_read(
    void *storage,
    BYTE *buff,
    LBA_t sector,
    UINT count)
{
    if (disk_file_test_fail || sector + count > DISK_FILE_TEST_EX_SECTORS) {
        return RES_ERROR;
    }
    memcpy(buff, &disk_file_test_ex_data[sector * FF_MAX_SS], count * FF_MAX_SS);
    return RES_OK;
}

static DRESULT disk_file_test_write(
    void *storage,
    const BYTE *buff,
    LBA_t sector,
    UINT count)
{
    if (sector + count > DISK_FILE_TEST_EX_SECTORS) {
        return RES_ERROR;
    }
    memcpy(&disk_file_test_ex_data[sector * FF_MAX_SS], buff, count * FF_MAX_SS);
    return RES_OK;
}

static DRESULT disk_file_test_ioctl(
    void *storage,
    BYTE cmd,
    void *buff)
{
    if (cmd == GET_SECTOR_COUNT) {
        *(LBA_t *) buff = DISK_FILE_TEST_EX_SECTORS;
        return RES_OK;
    }
    return test_disk_ioctl(storage, cmd, buff);
}

/**
 * Checks that the file of path holds text
 */
static enum greatest_test_res disk_file_test_content(
    const char *path,
    const char *text)
{
    char data[32];
    UINT len;
    FIL fil;

    ASSERT_EQ_FMT(FR_OK, f_open(&fil, path, FA_READ), "%d");
    ASSERT_EQ(FR_OK, f_read(&fil, data, sizeof(data), &len));
    ASSERT_EQ(FR_OK, f_close(&fil));
    ASSERT_EQ(strlen(text), len);
    ASSERT_MEM_EQ(text, data, len);
    PASS();
}

/**
 * Checks that every change of path, open for writing, is refused; other is another file on the disk
 */
static enum greatest_test_res disk_file_test_refused(
    const char *path,
    const char *other)
{
    disk_file_t file;
    char to[64];

    snprintf(to, sizeof(to), "%s.new", other);
    ASSERT_EQ_FMT(FR_LOCKED, disk_file_remove(path, &file.fil), "%d");
    ASSERT_EQ_FMT(FR_LOCKED, disk_file_rename(path, to, false, &file.fil), "%d");
    ASSERT_EQ_FMT(FR_LOCKED, disk_file_rename(path, other, true, &file.fil), "%d");
    ASSERT_EQ_FMT(FR_LOCKED, disk_file_rename(other, path, true, &file.fil), "%d");
    ASSERT_EQ_FMT(FR_LOCKED, disk_file_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS), "%d");
    ASSERT_EQ_FMT(FR_LOCKED, disk_file_open(&file, path, FA_WRITE | FA_OPEN_APPEND), "%d");
    /* Nothing to replace: the results of f_rename() and f_open() */
    ASSERT_EQ_FMT(FR_EXIST, disk_file_rename(other, path, false, &file.fil), "%d");
    ASSERT_EQ_FMT(FR_EXIST, disk_file_open(&file, path, FA_WRITE | FA_CREATE_NEW), "%d");
    PASS();
}

/* Two files open for writing in the directory dir, one in the directory itself and one in `sub` */
TEST disk_file_test_protect(
    const char *dir)
{
    char sub[32];
    char a[64];
    char b[64];
    char upper[64];
    char other[64];
    disk_file_t file_a;
    disk_file_t file_b;
    FILINFO fno;
    UINT written;
    FIL probe;

    snprintf(sub, sizeof(sub), "%s/sub", dir);
    snprintf(a, sizeof(a), "%s/first file.txt", dir);
    snprintf(b, sizeof(b), "%s/first file.txt", sub);
    snprintf(upper, sizeof(upper), "%s/SUB/FIRST File.TXT", dir);
    snprintf(other, sizeof(other), "%s/other", dir);
    ASSERT_EQ(FR_OK, f_mkdir(sub));
    ASSERT_EQ(0, test_disk_file(other, "other", 5));
    /* a is new, b exists with data */
    ASSERT_EQ(0, test_disk_file(b, "before", 6));
    ASSERT_EQ(FR_OK, disk_file_open(&file_a, a, FA_WRITE | FA_CREATE_NEW));
    ASSERT_EQ(FR_OK, disk_file_open(&file_b, b, FA_WRITE | FA_CREATE_ALWAYS));
    ASSERT_EQ(FR_OK, f_write(&file_a.fil, "one", 3, &written));
    ASSERT_EQ(FR_OK, f_write(&file_b.fil, "two", 3, &written));
    /* As the recorder does; the entry stays the same */
    ASSERT_EQ(FR_OK, f_sync(&file_b.fil));

    CHECK_CALL(disk_file_test_refused(a, other));
    CHECK_CALL(disk_file_test_refused(b, other));
    CHECK_CALL(disk_file_test_refused(upper, other));
    ASSERT_EQ(FR_OK, f_stat(b, &fno));
    /* exFAT has no 8.3 names */
    if (strchr(fno.altname, '~') != NULL) {
        snprintf(upper, sizeof(upper), "%s/%s", sub, fno.altname);
        CHECK_CALL(disk_file_test_refused(upper, other));
    } else {
        ASSERT_EQ(FS_EXFAT, file_b.fil.obj.fs->fs_type);
    }
    CHECK_CALL(disk_file_test_content(other, "other"));
    CHECK_CALL(disk_file_test_content(b, "two"));
    ASSERT_EQ(FR_DENIED, disk_file_remove(sub, &probe));

    /* Each close frees its own file, also one that is not the last opened */
    ASSERT_EQ(FR_OK, disk_file_close(&file_a));
    CHECK_CALL(disk_file_test_content(a, "one"));
    CHECK_CALL(disk_file_test_refused(b, other));
    ASSERT_EQ(FR_OK, disk_file_rename(a, other, true, &probe));
    CHECK_CALL(disk_file_test_content(other, "one"));
    ASSERT_EQ(FR_OK, f_write(&file_b.fil, "!", 1, &written));
    ASSERT_EQ(FR_OK, disk_file_close(&file_b));
    CHECK_CALL(disk_file_test_content(b, "two!"));

    /* A directory is no target to replace */
    ASSERT_EQ(FR_EXIST, disk_file_rename(b, sub, true, &probe));
    /* The same file in other case */
    snprintf(upper, sizeof(upper), "%s/FIRST File.TXT", sub);
    ASSERT_EQ(FR_OK, disk_file_rename(b, upper, true, &probe));
    CHECK_CALL(disk_file_test_content(b, "two!"));
    ASSERT_EQ(FR_OK, disk_file_remove(b, &probe));
    ASSERT_EQ(FR_NO_FILE, disk_file_remove(b, &probe));
    ASSERT_EQ(FR_OK, disk_file_remove(sub, &probe));
    ASSERT_EQ(FR_OK, disk_file_remove(other, &probe));
    PASS();
}

/* A failed open registers nothing; an error of the check changes nothing, and a failed close frees the file */
TEST disk_file_test_failure(
    void)
{
    disk_file_t file;
    disk_file_t second;
    UINT written;
    FIL probe;

    ASSERT_EQ(FR_NO_PATH, disk_file_open(&file, "/ex/none/f", FA_WRITE | FA_CREATE_ALWAYS));
    ASSERT_EQ(0, test_disk_file("/ex/f", "f", 1));
    ASSERT_EQ(FR_EXIST, disk_file_open(&file, "/ex/f", FA_WRITE | FA_CREATE_NEW));
    /* The object of the failed open is free for another use, and nothing refuses the file */
    memset(&file, 0xff, sizeof(file));
    ASSERT_EQ(FR_OK, disk_file_open(&second, "/ex/f", FA_WRITE | FA_OPEN_EXISTING));

    ASSERT_EQ(FR_OK, f_write(&second.fil, "g", 1, &written));
    /* A mount of the volume again, as after the exchange of a card: the open file is lost */
    ASSERT_EQ(FR_OK, f_mount(second.fil.obj.fs, "/ex", 0));
    disk_file_test_fail = true;
    ASSERT_EQ(FR_DISK_ERR, disk_file_remove("/ex/f", &probe));
    ASSERT_EQ(FR_DISK_ERR, disk_file_rename("/ex/f", "/ex/g", true, &probe));
    disk_file_test_fail = false;
    ASSERT_EQ(FR_OK, disk_file_rename("/ex/f", "/ex/g", true, &probe));
    CHECK_CALL(disk_file_test_content("/ex/g", "f"));
    ASSERT_EQ(FR_INVALID_OBJECT, disk_file_close(&second));
    ASSERT_EQ(FR_OK, disk_file_remove("/ex/g", &probe));
    PASS();
}

SUITE(disk_file_suite)
{
    greatest_set_test_suffix("fat");
    RUN_TEST1(disk_file_test_protect, "/int");
    greatest_set_test_suffix("exfat");
    RUN_TEST1(disk_file_test_protect, "/ex");
    RUN_TEST(disk_file_test_failure);
}

GREATEST_MAIN_DEFS();

static bool disk_file_test_start(
    void)
{
    static disk_access_t dacc = {
        .name = "ex",
        .initialize = test_disk_status,
        .status = test_disk_status,
        .read = disk_file_test_read,
        .write = disk_file_test_write,
        .ioctl = disk_file_test_ioctl,
    };
    static BYTE work[4 * FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_EXFAT};

    return test_disk_start() && disk_access_register(&dacc) == 0 && f_mkfs("/ex", &parm, work, sizeof(work)) == FR_OK;
}

static void disk_file_test_task(
    void *storage)
{
    if (!disk_file_test_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(disk_file_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, disk_file_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
