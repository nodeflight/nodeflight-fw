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

#include <stdint.h>

/**
 * USB device, composed of functions
 *
 * Each function, such as a serial port or a disk, registers with usb_device_register(). The device numbers the
 * interfaces, endpoints and strings, and builds the descriptors.
 *
 * The device connects to the host USB_DEVICE_CONNECT_DELAY_MS after the last registration. A later registration
 * disconnects it, and it connects again with the new descriptors after the same delay.
 *
 * All callbacks run in the USB task.
 */

#define USB_DEVICE_CONNECT_DELAY_MS 200

typedef struct usb_function_s usb_function_t;
typedef struct usb_function_ids_s usb_function_ids_t;

/**
 * The first number of each kind that is assigned to a function. The function owns consecutive numbers from there on,
 * as many as it has registered.
 */
struct usb_function_ids_s {
    uint8_t itf;
    uint8_t ep_in;  /**< Endpoint address, including the direction bit */
    uint8_t ep_out; /**< Endpoint address */
    uint8_t str;    /**< String with the name of the function. The only string of a function */
};

struct usb_function_s {
    /**
     * Name of the function, shown by the host. ASCII
     */
    const char *name;

    uint8_t num_itf;
    uint8_t num_ep_in;
    uint8_t num_ep_out;

    /**
     * Number of bytes written by write_desc
     */
    uint16_t desc_size;

    /**
     * Writes the part of the configuration descriptor that belongs to the function
     */
    void (*write_desc)(
        const usb_function_t *function,
        uint8_t *desc,
        const usb_function_ids_t *first);

    /**
     * The host has configured the device. Transfers started before are lost. Optional
     */
    void (*mounted)(
        const usb_function_t *function);

    /**
     * The host has stopped using the device: it unconfigured or suspended the device, or the cable is unplugged.
     * Optional
     */
    void (*stopped)(
        const usb_function_t *function);

    /**
     * Called after USB events, and after usb_device_wakeup(). Optional
     */
    void (*poll)(
        const usb_function_t *function);
};

/**
 * Adds a function to the device
 *
 * Only called from the task that loads the configuration.
 *
 * @param function  Description of the function, which must remain valid. The callbacks receive it, so a function
 *                  embeds it in its own state
 *
 * @return 0, or -1 if the function does not fit in the device, or if the hardware is not available
 */
int usb_device_register(
    const usb_function_t *function);

/**
 * Disconnects the device, and connects it again USB_DEVICE_CONNECT_DELAY_MS after the last request or registration
 *
 * A function calls it when its descriptors or the answers to class requests of the enumeration change, so the host
 * enumerates the device again. Only called from the task that loads the configuration, after a registration succeeded.
 */
void usb_device_reconnect(
    void);

/**
 * Requests a call to poll of the functions, from any task
 */
void usb_device_wakeup(
    void);
