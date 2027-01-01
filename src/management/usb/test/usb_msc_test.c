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
                                       "mod - usb_msc card\n"
                                       "end disk\n";

/* Sense data, as sense key, additional sense code and qualifier */
#define USB_MSC_TEST_NO_MEDIUM 0x023a00
#define USB_MSC_TEST_CHANGED   0x062800

/* A sector behind the files of the test */
#define USB_MSC_TEST_FREE_SECTOR (TEST_DISK_SECTORS - 1)

#define USB_MSC_TEST_CARD_LUN 1

/* A reader without a card, with one that is not initialized, or with one that is; with the data of the other disk */
typedef enum usb_msc_test_card_e {
    USB_MSC_TEST_CARD_NONE = 0,
    USB_MSC_TEST_CARD_INSERTED,
    USB_MSC_TEST_CARD_READY
} usb_msc_test_card_t;

static usb_msc_test_card_t usb_msc_test_card;

static int usb_msc_test_card_initialize(
    void *storage)
{
    if (usb_msc_test_card == USB_MSC_TEST_CARD_NONE) {
        return -1;
    }
    usb_msc_test_card = USB_MSC_TEST_CARD_READY;
    return 0;
}

static bool usb_msc_test_card_is_ready(
    void *storage)
{
    return usb_msc_test_card == USB_MSC_TEST_CARD_READY;
}

static int usb_msc_test_card_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    return usb_msc_test_card_is_ready(storage) ? test_disk_read(storage, dst, sector, count) : -1;
}

static int usb_msc_test_card_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    return usb_msc_test_card_is_ready(storage) ? test_disk_write(storage, src, sector, count) : -1;
}

static const disk_driver_t usb_msc_test_card_driver = {
    .read_only = false,
    .initialize = usb_msc_test_card_initialize,
    .is_ready = usb_msc_test_card_is_ready,
    .read = usb_msc_test_card_read,
    .write = usb_msc_test_card_write,
    .sync = test_disk_sync,
    .get_sector_count = test_disk_get_sector_count,
};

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

/* A card that is inserted or replaced while the computer has the disk: the next export finds it, and the computer sees
 * a change of the medium */
TEST usb_msc_test_card_change(
    void)
{
    const disk_access_t *disk = disk_access_get("card");
    uint8_t block[FF_MAX_SS];
    int i;

    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(disk));
    ASSERT_FALSE(tud_msc_test_unit_ready_cb(USB_MSC_TEST_CARD_LUN));
    ASSERT_EQ_FMT(USB_MSC_TEST_NO_MEDIUM, test_usb_device_get_sense(), "%06x");

    usb_msc_test_card = USB_MSC_TEST_CARD_INSERTED;
    ASSERT_FALSE(tud_msc_test_unit_ready_cb(USB_MSC_TEST_CARD_LUN));
    ASSERT_EQ_FMT(USB_MSC_TEST_NO_MEDIUM, test_usb_device_get_sense(), "%06x");
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(disk));
    ASSERT_EQ(DISK_ACCESS_OWNER_HOST, disk_access_get_owner(disk));
    ASSERT_FALSE(tud_msc_test_unit_ready_cb(USB_MSC_TEST_CARD_LUN));
    ASSERT_EQ_FMT(USB_MSC_TEST_CHANGED, test_usb_device_get_sense(), "%06x");
    ASSERT(tud_msc_test_unit_ready_cb(USB_MSC_TEST_CARD_LUN));
    ASSERT_EQ(FF_MAX_SS, tud_msc_read10_cb(USB_MSC_TEST_CARD_LUN, 0, 0, block, sizeof(block)));

    /* An export with a card in use changes nothing */
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(disk));
    ASSERT(tud_msc_test_unit_ready_cb(USB_MSC_TEST_CARD_LUN));

    /* Another card, found by a failed access. The computer does not ask for the medium before the export */
    for (i = 0; i < 2; i++) {
        usb_msc_test_card = USB_MSC_TEST_CARD_INSERTED;
        ASSERT_EQ(
            -1,
            i > 0 ? tud_msc_write10_cb(USB_MSC_TEST_CARD_LUN, 0, 0, block, sizeof(block))
                  : tud_msc_read10_cb(USB_MSC_TEST_CARD_LUN, 0, 0, block, sizeof(block)));
        ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(disk));
        ASSERT_FALSE(tud_msc_test_unit_ready_cb(USB_MSC_TEST_CARD_LUN));
        ASSERT_EQ_FMT(USB_MSC_TEST_CHANGED, test_usb_device_get_sense(), "%06x");
        ASSERT(tud_msc_test_unit_ready_cb(USB_MSC_TEST_CARD_LUN));
    }
    ASSERT(tud_msc_start_stop_cb(USB_MSC_TEST_CARD_LUN, 0, false, true));
    PASS();
}

/* TinyUSB passes the LUN of the computer unchecked */
TEST usb_msc_test_unknown_lun(
    void)
{
    ASSERT_EQ(2, tud_msc_get_maxlun_cb());
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(usb_msc_test_disk()));
    CHECK_CALL(usb_msc_test_host_refused(2));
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
    RUN_TEST(usb_msc_test_card_change);
    RUN_TEST(usb_msc_test_unknown_lun);
}

GREATEST_MAIN_DEFS();

static void usb_msc_test_task(
    void *storage)
{
    if (!test_disk_start() || disk_access_register(&usb_msc_test_card_driver, "card", test_disk_data) < 0 ||
        test_disk_load(usb_msc_test_cfg, strlen(usb_msc_test_cfg)) < 0 || test_usb_device_get_function() == NULL) {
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
