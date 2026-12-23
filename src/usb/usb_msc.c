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
 * `mod - usb_msc <disk>` exports the registered disk `<disk>` as the only LUN. The disk is writable over USB unless its
 * status has STA_PROTECT. One instance.
 *
 * The host and FatFs on the target access the disk without a lock. For `int`, both only copy from flash.
 */

#include "usb/usb_device.h"

#include "core/module.h"
#include "core/config.h"
#include "core/disk_access.h"

#include "tusb.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* FatFs is built for 512 B sectors, and CFG_TUD_MSC_EP_BUFSIZE holds one */
#define USB_MSC_BLOCK_SIZE 512
#define USB_MSC_EP_SIZE    64

static int usb_msc_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args);

static void usb_msc_write_desc(
    uint8_t *desc,
    const usb_function_ids_t *first);

/* The single instance, for the callbacks of TinyUSB */
static disk_access_t *usb_msc_disk = NULL;

MD_DECL(usb_msc, usb_msc_init,
    MD_DECL_ARGS(
        MD_ARG_DECL("disk", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_STRING, 0)
    )
);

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

    if (usb_msc_disk != NULL) {
        return -1;
    }

    disk = disk_access_get(args[0].name);
    if (disk == NULL) {
        cf_error("Unknown disk %s", args[0].name);
        return -1;
    }

    /* FatFs initializes a disk only on its first access on the target, which may never come */
    disk->initialize(disk->storage);

    usb_msc_disk = disk;
    return usb_device_register(&usb_msc_function);
}

/*
 * Functions below run in the USB task
 */

void usb_msc_write_desc(
    uint8_t *desc,
    const usb_function_ids_t *first)
{
    const uint8_t msc_desc[TUD_MSC_DESC_LEN] = {
        TUD_MSC_DESCRIPTOR(first->itf, first->str, first->ep_out, first->ep_in, USB_MSC_EP_SIZE)
    };
    memcpy(desc, msc_desc, sizeof(msc_desc));
}

bool tud_msc_test_unit_ready_cb(
    uint8_t lun)
{
    DSTATUS status = usb_msc_disk->status(usb_msc_disk->storage);
    return !(status & (STA_NOINIT | STA_NODISK));
}

void tud_msc_capacity_cb(
    uint8_t lun,
    uint32_t *block_count,
    uint16_t *block_size)
{
    /* Unchanged by a failed ioctl: an empty disk */
    LBA_t count = 0;

    usb_msc_disk->ioctl(usb_msc_disk->storage, GET_SECTOR_COUNT, &count);
    *block_count = count;
    *block_size = USB_MSC_BLOCK_SIZE;
}

bool tud_msc_is_writable_cb(
    uint8_t lun)
{
    return !(usb_msc_disk->status(usb_msc_disk->storage) & STA_PROTECT);
}

/* With an endpoint buffer of one block, offset is 0 and bufsize one block. A failure sets the sense in TinyUSB */

int32_t tud_msc_read10_cb(
    uint8_t lun,
    uint32_t lba,
    uint32_t offset,
    void *buffer,
    uint32_t bufsize)
{
    if (RES_OK != usb_msc_disk->read(usb_msc_disk->storage, buffer, lba, bufsize / USB_MSC_BLOCK_SIZE)) {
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
    if (RES_OK != usb_msc_disk->write(usb_msc_disk->storage, buffer, lba, bufsize / USB_MSC_BLOCK_SIZE)) {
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
