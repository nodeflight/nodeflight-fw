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

#include "management/usb/test/test_usb_device.h"

#include "tusb.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static const usb_function_t *test_usb_device_function;
static uint32_t test_usb_device_sense;

const usb_function_t *test_usb_device_get_function(
    void)
{
    return test_usb_device_function;
}

uint32_t test_usb_device_get_sense(
    void)
{
    return test_usb_device_sense;
}

int usb_device_register(
    const usb_function_t *function)
{
    test_usb_device_function = function;
    return 0;
}

void usb_device_reconnect(
    void)
{
}

bool tud_msc_set_sense(
    uint8_t lun,
    uint8_t sense_key,
    uint8_t add_sense_code,
    uint8_t add_sense_qualifier)
{
    test_usb_device_sense = (uint32_t) sense_key << 16 | (uint32_t) add_sense_code << 8 | add_sense_qualifier;
    return true;
}
