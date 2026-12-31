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

#include "core/interface_types.h"
#include "management/usb/usb_vcp_md.h"

#include "integration/rtos.h"
#include "management/usb/usb_device.h"

#include <stdbool.h>
#include <stdint.h>

/* Power of two, as the positions wrap at 2^32 */
#define USB_VCP_TX_BUF_SIZE 4096

/* Instances: usb_vcp and usb_vcp2, two CDC interfaces. Sizes the tables of usb_vcp.c and CFG_TUD_CDC */
#define USB_VCP_NUM_INSTANCES 2

typedef struct usb_vcp_def_s usb_vcp_def_t;
typedef struct usb_vcp_if_s usb_vcp_if_t;

struct usb_vcp_def_s {
    uint8_t id; /* Instance, from 0: selects the name of the interface and the duplicate check */
};

#define USB_VCP_DEF(_ID)            \
    (void *) &(const usb_vcp_def_t) \
    {                               \
        .id = _ID,                  \
    }

/* Defined here, not in usb_vcp.c: the generated usb_vcp_md.c takes its size */
struct usb_vcp_if_s {
    if_serial_t header;
    if_serial_cf_t config;

    usb_function_t function;
    uint8_t cdc; /* Index of the CDC interface in TinyUSB: the order of registration among the instances */

    /*
     * TX. The positions count bytes since start, modulo 2^32. Protected by critical section:
     * tx_first <= tx_next <= tx_end <= tx_first + USB_VCP_TX_BUF_SIZE
     */
    uint8_t tx_buf[USB_VCP_TX_BUF_SIZE];
    uint32_t tx_first; /* Oldest byte not known to have reached the host */
    uint32_t tx_next;  /* Next byte to pass to TinyUSB */
    uint32_t tx_end;   /* Next byte to write */
    bool tx_stalled;   /* Data has been dropped, and the host has not read since */
    rtos_task_t *tx_task;

    rtos_task_t *rx_task;
};
