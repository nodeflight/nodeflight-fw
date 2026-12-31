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

#include "management/usb/usb_device.h"

#include <stdint.h>

/*
 * The USB device in the unit tests: what usb_msc.c needs of usb_device.c and of TinyUSB, without a controller. The test
 * calls the callbacks of the function in place of the USB task.
 */

/**
 * Returns the function registered last, or NULL
 */
const usb_function_t *test_usb_device_get_function(void);

/**
 * Returns the sense data set last: sense key, additional sense code and qualifier as 0xKKCCQQ
 */
uint32_t test_usb_device_get_sense(void);
