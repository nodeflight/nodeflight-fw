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
 * the number of LUNs only at enumeration. A disk is writable over USB unless its status has STA_PROTECT.
 *
 * The host and FatFs on the target access the disk without a lock. For `int`, both only copy from flash.
 */

#include "usb/usb_device.h"

#include "core/module.h"
#include "core/config.h"
#include "core/disk_access.h"
#include "usb/usb_msc_md.h"

#include "tusb.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* FatFs is built for 512 B sectors, and CFG_TUD_MSC_EP_BUFSIZE holds one */
#define USB_MSC_BLOCK_SIZE 512
#define USB_MSC_EP_SIZE    64

/* One per volume of today's targets: `int` and `ext` */
#define USB_MSC_MAX_LUNS   2

typedef struct usb_msc_lun_s usb_msc_lun_t;

struct usb_msc_lun_s {
    /* Publishes the LUN: stored last, after any other state of the entry */
    disk_access_t *volatile disk;
};

static void usb_msc_write_desc(
    uint8_t *desc,
    const usb_function_ids_t *first);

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
    .poll = NULL
};

int usb_msc_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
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
            cf_error("Dup disk %s", disk->name);
            return -1;
        }
    }
    if (lun >= USB_MSC_MAX_LUNS) {
        cf_error("LUNs >%d", USB_MSC_MAX_LUNS);
        return -1;
    }

    /* FatFs initializes a disk only on its first access on the target, which may never come */
    disk->initialize(disk->storage);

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

void usb_msc_write_desc(
    uint8_t *desc,
    const usb_function_ids_t *first)
{
    const uint8_t msc_desc[TUD_MSC_DESC_LEN] = {
        TUD_MSC_DESCRIPTOR(first->itf, first->str, first->ep_out, first->ep_in, USB_MSC_EP_SIZE)
    };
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
    disk_access_t *disk = usb_msc_get_disk(lun);
    return disk != NULL && !(disk->status(disk->storage) & (STA_NOINIT | STA_NODISK));
}

void tud_msc_capacity_cb(
    uint8_t lun,
    uint32_t *block_count,
    uint16_t *block_size)
{
    disk_access_t *disk = usb_msc_get_disk(lun);
    /* Unchanged by a failed ioctl or a LUN that does not exist: an empty disk */
    LBA_t count = 0;

    if (disk != NULL) {
        disk->ioctl(disk->storage, GET_SECTOR_COUNT, &count);
    }
    *block_count = count;
    *block_size = USB_MSC_BLOCK_SIZE;
}

bool tud_msc_is_writable_cb(
    uint8_t lun)
{
    disk_access_t *disk = usb_msc_get_disk(lun);
    return disk != NULL && !(disk->status(disk->storage) & STA_PROTECT);
}

/* With an endpoint buffer of one block, offset is 0 and bufsize one block. A failure sets the sense in TinyUSB */

int32_t tud_msc_read10_cb(
    uint8_t lun,
    uint32_t lba,
    uint32_t offset,
    void *buffer,
    uint32_t bufsize)
{
    disk_access_t *disk = usb_msc_get_disk(lun);

    if (disk == NULL || RES_OK != disk->read(disk->storage, buffer, lba, bufsize / USB_MSC_BLOCK_SIZE)) {
        return -1;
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
    disk_access_t *disk = usb_msc_get_disk(lun);

    if (disk == NULL || RES_OK != disk->write(disk->storage, buffer, lba, bufsize / USB_MSC_BLOCK_SIZE)) {
        return -1;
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
