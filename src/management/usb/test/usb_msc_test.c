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
 * Checks who can access a disk that `usb_msc` exports: the commands of the computer, as TinyUSB passes them to
 * usb_msc.c, and FatFs on the device, before, during and after the use as a USB disk.
 */

#include "management/usb/test/test_usb_device.h"
#include "core/disk_access.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"

#include "ff.h"
#include "tusb.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char usb_msc_test_cfg[] = "begin disk 0.1\n"
                                       "mod - usb_msc int\n"
                                       "end disk\n";

/* Sense data, as sense key, additional sense code and qualifier */
#define USB_MSC_TEST_NO_MEDIUM 0x023a00
#define USB_MSC_TEST_CHANGED   0x062800

/* A sector behind the files of the test */
#define USB_MSC_TEST_FREE_SECTOR (TEST_DISK_SECTORS - 1)

static disk_access_t *usb_msc_test_disk(
    void)
{
    return disk_access_get("int");
}

/**
 * Checks that the computer reaches nothing of LUN lun, and changes nothing
 */
static enum greatest_test_res usb_msc_test_host_refused(
    uint8_t lun)
{
    static uint8_t before[sizeof(test_disk_data)];
    uint8_t block[FF_MAX_SS];
    uint32_t count = 1;
    uint16_t size = 0;

    memcpy(before, test_disk_data, sizeof(before));
    memset(block, 0xa5, sizeof(block));
    ASSERT_FALSE(tud_msc_test_unit_ready_cb(lun));
    ASSERT_EQ_FMT(USB_MSC_TEST_NO_MEDIUM, test_usb_device_get_sense(), "%06x");
    tud_msc_capacity_cb(lun, &count, &size);
    ASSERT_EQ(0, count);
    ASSERT_EQ(-1, tud_msc_write10_cb(lun, 0, 0, block, sizeof(block)));
    ASSERT_EQ(-1, tud_msc_read10_cb(lun, 0, 0, block, sizeof(block)));
    ASSERT_EQ(0xa5, block[0]);
    ASSERT_MEM_EQ(before, test_disk_data, sizeof(before));
    PASS();
}

/**
 * Checks that the computer finds a new medium, and reads and writes it
 */
static enum greatest_test_res usb_msc_test_host_access(
    void)
{
    uint8_t written[FF_MAX_SS];
    uint8_t block[FF_MAX_SS];
    uint32_t count = 0;
    uint16_t size = 0;

    ASSERT_FALSE(tud_msc_test_unit_ready_cb(0));
    ASSERT_EQ_FMT(USB_MSC_TEST_CHANGED, test_usb_device_get_sense(), "%06x");
    ASSERT(tud_msc_test_unit_ready_cb(0));
    tud_msc_capacity_cb(0, &count, &size);
    ASSERT_EQ(TEST_DISK_SECTORS, count);
    ASSERT_EQ(FF_MAX_SS, size);
    ASSERT_EQ(FF_MAX_SS, tud_msc_read10_cb(0, 0, 0, block, sizeof(block)));
    ASSERT_MEM_EQ(test_disk_data, block, sizeof(block));
    memset(written, 0x5a, sizeof(written));
    ASSERT_EQ(FF_MAX_SS, tud_msc_write10_cb(0, USB_MSC_TEST_FREE_SECTOR, 0, written, sizeof(written)));
    ASSERT_EQ(FF_MAX_SS, tud_msc_read10_cb(0, USB_MSC_TEST_FREE_SECTOR, 0, block, sizeof(block)));
    ASSERT_MEM_EQ(written, block, sizeof(block));
    PASS();
}

static enum greatest_test_res usb_msc_test_target_access(
    void)
{
    FILINFO info;

    ASSERT_EQ(DISK_ACCESS_OWNER_TARGET, disk_access_get_owner(usb_msc_test_disk()));
    ASSERT_EQ(0, test_disk_file("/int/a.txt", "one", 3));
    ASSERT_EQ(FR_OK, f_stat("/int/a.txt", &info));
    ASSERT_EQ(3, info.fsize);
    PASS();
}

static enum greatest_test_res usb_msc_test_target_refused(
    void)
{
    static uint8_t before[sizeof(test_disk_data)];
    FILINFO info;
    FIL fil;

    memcpy(before, test_disk_data, sizeof(before));
    ASSERT_EQ(DISK_ACCESS_OWNER_HOST, disk_access_get_owner(usb_msc_test_disk()));
    ASSERT_EQ(FR_NOT_READY, f_stat("/int/a.txt", &info));
    ASSERT_EQ(FR_NOT_READY, f_open(&fil, "/int/b.txt", FA_WRITE | FA_CREATE_ALWAYS));
    ASSERT_EQ(FR_NOT_READY, f_unlink("/int/a.txt"));
    ASSERT_FALSE(disk_access_hold(usb_msc_test_disk()));
    ASSERT_MEM_EQ(before, test_disk_data, sizeof(before));
    PASS();
}

/**
 * The computer gives the disk back by an eject, or by the end of its use of the device
 *
 * @verifies nffwmgt-file-4@1
 */
TEST usb_msc_test_owner(
    bool eject)
{
    CHECK_CALL(usb_msc_test_host_refused(0));
    CHECK_CALL(usb_msc_test_target_access());

    /* As for an open file of NFCP or of a recorder */
    ASSERT(disk_access_hold(usb_msc_test_disk()));
    ASSERT_EQ(DISK_ACCESS_EXPORT_BUSY, disk_access_export(usb_msc_test_disk()));
    CHECK_CALL(usb_msc_test_host_refused(0));
    CHECK_CALL(usb_msc_test_target_access());
    disk_access_release(usb_msc_test_disk());

    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(usb_msc_test_disk()));
    CHECK_CALL(usb_msc_test_host_access());
    CHECK_CALL(usb_msc_test_target_refused());
    /* A stop without an eject is a sleep of the disk */
    ASSERT(tud_msc_start_stop_cb(0, 0, false, false));
    CHECK_CALL(usb_msc_test_target_refused());

    if (eject) {
        ASSERT(tud_msc_start_stop_cb(0, 0, false, true));
    } else {
        test_usb_device_get_function()->stopped(test_usb_device_get_function());
    }
    CHECK_CALL(usb_msc_test_host_refused(0));
    CHECK_CALL(usb_msc_test_target_access());
    PASS();
}

/* TinyUSB passes the LUN of the computer unchecked */
TEST usb_msc_test_unknown_lun(
    void)
{
    ASSERT_EQ(1, tud_msc_get_maxlun_cb());
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(usb_msc_test_disk()));
    CHECK_CALL(usb_msc_test_host_refused(1));
    CHECK_CALL(usb_msc_test_host_refused(UINT8_MAX));
    ASSERT(tud_msc_start_stop_cb(UINT8_MAX, 0, false, true));
    ASSERT_EQ(DISK_ACCESS_OWNER_HOST, disk_access_get_owner(usb_msc_test_disk()));
    ASSERT(tud_msc_start_stop_cb(0, 0, false, true));
    PASS();
}

SUITE(usb_msc_test_suite)
{
    greatest_set_test_suffix("eject");
    RUN_TEST1(usb_msc_test_owner, true);
    greatest_set_test_suffix("stopped");
    RUN_TEST1(usb_msc_test_owner, false);
    RUN_TEST(usb_msc_test_unknown_lun);
}

GREATEST_MAIN_DEFS();

static void usb_msc_test_task(
    void *storage)
{
    if (!test_disk_start() || test_disk_load(usb_msc_test_cfg, strlen(usb_msc_test_cfg)) < 0 ||
        test_usb_device_get_function() == NULL) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(usb_msc_test_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, usb_msc_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
