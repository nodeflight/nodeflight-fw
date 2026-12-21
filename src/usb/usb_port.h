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
 * Port of the USB device to the hardware, implemented by the platform
 *
 * The interrupt handler of the port calls tusb_int_handler(usb_port.rhport, true).
 */

typedef struct usb_port_s usb_port_t;

struct usb_port_s {
    /**
     * Number of the root hub port in TinyUSB
     */
    uint8_t rhport;

    /**
     * Number of endpoints beside the control endpoint
     */
    uint8_t num_ep_in;
    uint8_t num_ep_out;
};

extern const usb_port_t usb_port;

/**
 * Prepares pins, clock and interrupt, before TinyUSB starts the controller
 *
 * @return 0, or -1 if a pin is in use
 */
int usb_port_init(
    void);

/**
 * Writes the serial number, unique for the chip, as a string
 */
void usb_port_get_serial(
    char *dst,
    int size);
