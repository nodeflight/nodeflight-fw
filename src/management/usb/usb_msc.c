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

/**
 * Disk over USB (mass storage, SCSI over bulk-only transport), a function of the USB device
 *
 * Each `mod - usb_msc <disk>` line exports the registered disk `<disk>` as the next LUN of the one MSC interface, up to
 * USB_MSC_MAX_LUNS. The first line registers the function; each later line reconnects the device, since the host reads
 * the number of LUNs only at enumeration. A disk is writable over USB unless it is read-only.
 *
 * The host accesses a disk only while it owns it (core/disk_access.h): NFCP `FILE EXPORT` hands it over, and a
 * START STOP UNIT with eject, the unconfiguration or suspension of the device, or a restart hands it back. While the
 * target owns a disk, its LUN reports no medium, so the host shows the device and mounts nothing. The first TEST
 * UNIT READY after the export reports a medium change, so the host drops what it cached of the disk.
 *
 * Sense data, as sense key, additional sense code and qualifier:
 * - Target owns the disk, or the disk has no medium: NOT READY, MEDIUM NOT PRESENT (0x02, 0x3a, 0x00)
 * - Host owns the disk, first TEST UNIT READY: UNIT ATTENTION, NOT READY TO READY CHANGE, MEDIUM MAY HAVE CHANGED
 *   (0x06, 0x28, 0x00)
 */

#include "management/usb/usb_device.h"

#include "core/module.h"
#include "core/config.h"
#include "core/disk_access.h"
#include "management/usb/usb_msc_md.h"

#include "tusb.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* CFG_TUD_MSC_EP_BUFSIZE holds one */
#define USB_MSC_BLOCK_SIZE DISK_ACCESS_SECTOR_SIZE
#define USB_MSC_EP_SIZE    64

/* One per volume of today's targets: `int` and `ext` */
#define USB_MSC_MAX_LUNS 2

typedef struct usb_msc_lun_s usb_msc_lun_t;

/* What the host has been told of the medium of a LUN; written in the USB task only */
typedef enum usb_msc_medium_s {
    USB_MSC_MEDIUM_ABSENT = 0,
    USB_MSC_MEDIUM_PRESENT
} usb_msc_medium_t;

struct usb_msc_lun_s {
    /* Publishes the LUN: stored last, after any other state of the entry */
    disk_access_t *volatile disk;

    usb_msc_medium_t medium;
};

static void usb_msc_write_desc(
    const usb_function_t *function,
    uint8_t *desc,
    const usb_function_ids_t *first);

static void usb_msc_stopped(const usb_function_t *function);

/*
 * The callbacks in the USB task read the table without a lock while the config task fills it. Entries fill in order
 * and never empty, so the LUNs are the entries before the first one without a disk.
 */
static usb_msc_lun_t usb_msc_luns[USB_MSC_MAX_LUNS];

static const usb_function_t usb_msc_function = {
    .name = "NodeFlight disk",
    .num_itf = 1,
    .num_ep_in = 1,
    .num_ep_out = 1,
    .desc_size = TUD_MSC_DESC_LEN,
    .write_desc = usb_msc_write_desc,
    .mounted = NULL,
    .stopped = usb_msc_stopped,
    .poll = NULL,
};

MD_NO_STORAGE(usb_msc);

int usb_msc_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    disk_access_t *disk;
    uint8_t lun;

    disk = disk_access_get(args[USB_MSC_ARG_DISK].name);
    if (disk == NULL) {
        cf_error("Unknown disk %s", args[USB_MSC_ARG_DISK].name);
        return -1;
    }

    for (lun = 0; lun < USB_MSC_MAX_LUNS && usb_msc_luns[lun].disk != NULL; lun++) {
        if (usb_msc_luns[lun].disk == disk) {
            cf_error("Dup disk %s", disk_access_get_name(disk));
            return -1;
        }
    }
    if (lun >= USB_MSC_MAX_LUNS) {
        cf_error("LUNs >%d", USB_MSC_MAX_LUNS);
        return -1;
    }

    disk_access_allow_export(disk);

    /*
     * Published before the host can ask for it: LUN 0 before the MSC interface exists, a later LUN before the
     * reconnect. A failed registration takes LUN 0 back before any callback can see it.
     */
    usb_msc_luns[lun].disk = disk;
    if (lun == 0) {
        if (usb_device_register(&usb_msc_function) < 0) {
            usb_msc_luns[lun].disk = NULL;
            return -1;
        }
    } else {
        usb_device_reconnect();
    }
    return 0;
}

/*
 * Functions below run in the USB task
 */

/**
 * Returns the disk of a LUN, or NULL for a LUN that does not exist, since TinyUSB passes the LUN of the host unchecked
 */
static disk_access_t *usb_msc_get_disk(
    uint8_t lun)
{
    return (lun < USB_MSC_MAX_LUNS) ? usb_msc_luns[lun].disk : NULL;
}

/**
 * Returns the disk of a LUN if the host owns it, else NULL
 */
static disk_access_t *usb_msc_get_host_disk(
    uint8_t lun)
{
    disk_access_t *disk = usb_msc_get_disk(lun);
    return (disk != NULL && disk_access_get_owner(disk) == DISK_ACCESS_OWNER_HOST) ? disk : NULL;
}

/* Every disk returns to the target; the host gets one again at its next export */
void usb_msc_stopped(
    const usb_function_t *function)
{
    uint8_t lun;
    for (lun = 0; lun < USB_MSC_MAX_LUNS && usb_msc_luns[lun].disk != NULL; lun++) {
        disk_access_reclaim(usb_msc_luns[lun].disk);
        usb_msc_luns[lun].medium = USB_MSC_MEDIUM_ABSENT;
    }
}

void usb_msc_write_desc(
    const usb_function_t *function,
    uint8_t *desc,
    const usb_function_ids_t *first)
{
    const uint8_t msc_desc[TUD_MSC_DESC_LEN] = {
        TUD_MSC_DESCRIPTOR(first->itf, first->str, first->ep_out, first->ep_in, USB_MSC_EP_SIZE)};
    memcpy(desc, msc_desc, sizeof(msc_desc));
}

uint8_t tud_msc_get_maxlun_cb(
    void)
{
    uint8_t num_luns = 0;

    /* Never 0: the function exists only with LUN 0 */
    while (num_luns < USB_MSC_MAX_LUNS && usb_msc_luns[num_luns].disk != NULL) {
        num_luns++;
    }
    return num_luns;
}

bool tud_msc_test_unit_ready_cb(
    uint8_t lun)
{
    disk_access_t *disk = usb_msc_get_host_disk(lun);

    if (disk == NULL || !disk_access_is_ready(disk)) {
        if (lun < USB_MSC_MAX_LUNS) {
            usb_msc_luns[lun].medium = USB_MSC_MEDIUM_ABSENT;
        }
        tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3a, 0x00);
        return false;
    }
    if (usb_msc_luns[lun].medium == USB_MSC_MEDIUM_ABSENT) {
        /* Once per change: Linux takes the attention as a media change, retries, and reads the disk again */
        usb_msc_luns[lun].medium = USB_MSC_MEDIUM_PRESENT;
        tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28, 0x00);
        return false;
    }
    return true;
}

void tud_msc_capacity_cb(
    uint8_t lun,
    uint32_t *block_count,
    uint16_t *block_size)
{
    disk_access_t *disk = usb_msc_get_host_disk(lun);
    uint32_t count;

    /* No medium: a LUN that does not exist, a disk of the target, or a failure of the disk */
    if (disk == NULL || disk_access_get_sector_count(disk, &count) < 0) {
        count = 0;
    }
    *block_count = count;
    *block_size = USB_MSC_BLOCK_SIZE;
}

bool tud_msc_start_stop_cb(
    uint8_t lun,
    uint8_t power_condition,
    bool start,
    bool load_eject)
{
    disk_access_t *disk = usb_msc_get_disk(lun);

    /* Eject; a load of a medium changes nothing, the target exports the disk */
    if (disk != NULL && load_eject && !start) {
        disk_access_reclaim(disk);
        usb_msc_luns[lun].medium = USB_MSC_MEDIUM_ABSENT;
    }
    return true;
}

bool tud_msc_is_writable_cb(
    uint8_t lun)
{
    disk_access_t *disk = usb_msc_get_disk(lun);
    return disk != NULL && !disk_access_is_read_only(disk);
}

/*
 * With an endpoint buffer of one block, offset is 0 and bufsize one block. A failure sets the sense in TinyUSB: NOT
 * READY, MEDIUM NOT PRESENT. A disk that the target owns is never accessed
 */

/* The host has been told that the medium is gone. An export can initialize another card before the host asks again */
static int32_t usb_msc_access_failed(
    uint8_t lun)
{
    if (lun < USB_MSC_MAX_LUNS) {
        usb_msc_luns[lun].medium = USB_MSC_MEDIUM_ABSENT;
    }
    return -1;
}

int32_t tud_msc_read10_cb(
    uint8_t lun,
    uint32_t lba,
    uint32_t offset,
    void *buffer,
    uint32_t bufsize)
{
    disk_access_t *disk = usb_msc_get_host_disk(lun);

    if (disk == NULL || disk_access_read(disk, buffer, lba, bufsize / USB_MSC_BLOCK_SIZE) < 0) {
        return usb_msc_access_failed(lun);
    }
    return (int32_t) bufsize;
}

int32_t tud_msc_write10_cb(
    uint8_t lun,
    uint32_t lba,
    uint32_t offset,
    uint8_t *buffer,
    uint32_t bufsize)
{
    disk_access_t *disk = usb_msc_get_host_disk(lun);

    if (disk == NULL || disk_access_write(disk, buffer, lba, bufsize / USB_MSC_BLOCK_SIZE) < 0) {
        return usb_msc_access_failed(lun);
    }
    return (int32_t) bufsize;
}

void tud_msc_inquiry_cb(
    uint8_t lun,
    uint8_t vendor_id[8],
    uint8_t product_id[16],
    uint8_t product_rev[4])
{
    /* SCSI pads the fields with spaces, without a terminating NUL */
    memcpy(vendor_id, "NodeFlt ", 8);
    memcpy(product_id, "nodeflight      ", 16);
    memcpy(product_rev, "1   ", 4);
}

int32_t tud_msc_scsi_cb(
    uint8_t lun,
    const uint8_t scsi_cmd[16],
    void *buffer,
    uint16_t bufsize)
{
    /* TinyUSB handles the commands that a host needs for a disk. Sense: invalid command operation code */
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);
    return -1;
}
