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
 * Checks the owner of a disk in core/disk_access.c, on the disk `int` of test_disk.h in RAM, volume 0: the target
 * owns it at start; a hold blocks the export; while the host owns it, the diskio functions of FatFs refuse every
 * access and FatFs keeps nothing of the volume; after the reclaim, FatFs mounts the volume again and sees what the
 * host wrote. A disk whose name equals a registered one without regard to case is rejected, as is one
 * more than FatFs has volumes.
 */

#include "core/disk_access.h"
#include "core/test/test_disk.h"

#include "ff.h"
#include "diskio.h"

#include "greatest.h"

/* The disk as the host leaves it: a copy taken before the target changed it */
static uint8_t disk_access_test_image[sizeof(test_disk_data)];

static disk_access_t *disk_access_test_disk(
    void)
{
    return disk_access_get("int");
}

TEST disk_access_test_start(
    void)
{
    disk_access_t *dacc = disk_access_test_disk();

    ASSERT(dacc != NULL);
    ASSERT_EQ(DISK_ACCESS_OWNER_TARGET, disk_access_get_owner(dacc));
    /* No function exports it yet */
    ASSERT_EQ(DISK_ACCESS_EXPORT_NOT_EXPORTABLE, disk_access_export(dacc));
    ASSERT_EQ(DISK_ACCESS_OWNER_TARGET, disk_access_get_owner(dacc));
    PASS();
}

TEST disk_access_test_hold(
    void)
{
    disk_access_t *dacc = disk_access_test_disk();

    disk_access_allow_export(dacc);
    ASSERT(disk_access_hold(dacc));
    ASSERT(disk_access_hold(dacc));
    ASSERT_EQ(DISK_ACCESS_EXPORT_BUSY, disk_access_export(dacc));
    disk_access_release(dacc);
    ASSERT_EQ(DISK_ACCESS_EXPORT_BUSY, disk_access_export(dacc));
    disk_access_release(dacc);
    ASSERT_EQ(DISK_ACCESS_OWNER_TARGET, disk_access_get_owner(dacc));
    PASS();
}

/* FatFs keeps nothing of a volume across a handover, also without a call while the host owns it */
TEST disk_access_test_handover(
    void)
{
    disk_access_t *dacc = disk_access_test_disk();
    FILINFO fno;
    DIR dir;

    ASSERT_EQ(0, test_disk_file("/int/a.txt", "one", 3));
    memcpy(disk_access_test_image, test_disk_data, sizeof(test_disk_data));
    ASSERT_EQ(0, test_disk_file("/int/b.txt", "two", 3));
    /* The window of FatFs holds the directory with b.txt, and a DIR of it stays open */
    ASSERT_EQ(FR_OK, f_stat("/int/b.txt", &fno));
    ASSERT_EQ(FR_OK, f_opendir(&dir, "/int"));

    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(dacc));
    ASSERT_EQ(DISK_ACCESS_OWNER_HOST, disk_access_get_owner(dacc));
    /* Again: nothing changes */
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(dacc));
    ASSERT_EQ(DISK_ACCESS_OWNER_HOST, disk_access_get_owner(dacc));

    /* The host removes b.txt */
    memcpy(test_disk_data, disk_access_test_image, sizeof(test_disk_data));
    disk_access_reclaim(dacc);
    ASSERT_EQ(DISK_ACCESS_OWNER_TARGET, disk_access_get_owner(dacc));
    disk_access_reclaim(dacc);
    ASSERT_EQ(DISK_ACCESS_OWNER_TARGET, disk_access_get_owner(dacc));

    /* Mounted again: the directory as the host left it, and the DIR of before is invalid */
    ASSERT_EQ(FR_INVALID_OBJECT, f_readdir(&dir, &fno));
    ASSERT_EQ(FR_NO_FILE, f_stat("/int/b.txt", &fno));
    ASSERT_EQ(FR_OK, f_stat("/int/a.txt", &fno));
    ASSERT_EQ(3, fno.fsize);
    PASS();
}

/* While the host owns the disk, the diskio functions refuse every access, and FatFs with them */
TEST disk_access_test_refused(
    void)
{
    disk_access_t *dacc = disk_access_test_disk();
    FILINFO fno;
    DIR dir;
    BYTE block[FF_MAX_SS];

    ASSERT_EQ(FR_OK, f_opendir(&dir, "/int"));
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(dacc));
    ASSERT(disk_status(0) & STA_NOINIT);
    ASSERT(disk_initialize(0) & STA_NOINIT);
    ASSERT_EQ(RES_NOTRDY, disk_read(0, block, 0, 1));
    ASSERT_EQ(RES_NOTRDY, disk_write(0, block, 0, 1));
    ASSERT_EQ(RES_NOTRDY, disk_ioctl(0, CTRL_SYNC, NULL));
    ASSERT_EQ(FR_INVALID_OBJECT, f_readdir(&dir, &fno));
    ASSERT_EQ(FR_NOT_READY, f_stat("/int/a.txt", &fno));
    ASSERT_FALSE(disk_access_hold(dacc));

    disk_access_reclaim(dacc);
    ASSERT_EQ(FR_OK, f_stat("/int/a.txt", &fno));
    ASSERT(disk_access_hold(dacc));
    disk_access_release(dacc);
    PASS();
}

/* FatFs matches a volume name without regard to case, so a second disk of such a name is out of reach */
TEST disk_access_test_dup_name(
    void)
{
    static disk_access_t same = {.name = "int"};
    static disk_access_t other_case = {.name = "InT"};
    static disk_access_t prefix = {.name = "in", .status = test_disk_status};
    static disk_access_t longer = {.name = "int2", .status = test_disk_status};

    /* cf_error() reports the line of a load */
    ASSERT_EQ(0, test_disk_load("", 0));
    ASSERT_EQ(-1, disk_access_register(&same));
    ASSERT_EQ(-1, disk_access_register(&other_case));
    ASSERT_EQ(NULL, disk_access_get_by_index(1));
    ASSERT_EQ(0, disk_access_register(&prefix));
    ASSERT_EQ(0, disk_access_register(&longer));
    ASSERT_EQ(&prefix, disk_access_get_by_index(1));
    ASSERT_EQ(&longer, disk_access_get_by_index(2));
    PASS();
}

static uint8_t disk_access_test_full_logs;

static void disk_access_test_full_log(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    if (strstr(message, "Disks >4") != NULL) {
        disk_access_test_full_logs++;
    }
}

/* After disk_access_test_dup_name(), which leaves three disks */
TEST disk_access_test_full(
    void)
{
    static log_output_t output;
    static disk_access_t last = {.name = "last", .status = test_disk_status};
    static disk_access_t over = {.name = "over", .status = test_disk_status};

    log_register(&output, disk_access_test_full_log, NULL);
    ASSERT_EQ(0, disk_access_register(&last));
    ASSERT_EQ(-1, disk_access_register(&over));
    ASSERT_EQ(&last, disk_access_get_by_index(FF_VOLUMES - 1));
    ASSERT_EQ(NULL, disk_access_get("over"));
    rtos_delay(20);
    ASSERT_EQ(1, disk_access_test_full_logs);
    PASS();
}

SUITE(disk_access_suite)
{
    RUN_TEST(disk_access_test_start);
    RUN_TEST(disk_access_test_hold);
    RUN_TEST(disk_access_test_handover);
    RUN_TEST(disk_access_test_refused);
    /* Last: their disks stay registered */
    RUN_TEST(disk_access_test_dup_name);
    RUN_TEST(disk_access_test_full);
}

GREATEST_MAIN_DEFS();

static void disk_access_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(disk_access_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, disk_access_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
