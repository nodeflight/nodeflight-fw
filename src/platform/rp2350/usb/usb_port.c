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

#include "usb/usb_port.h"

#include "platform/platform.h"

#include "RP2350.h"

#include "tinyprintf.h"
#include "tusb.h"

#include <string.h>

/* Below the other peripherals: USB tolerates latency. Must be at least the max syscall priority of FreeRTOS */
#define USB_IRQ_PRIORITY 12

/* Endpoints 0 to 15 in both directions (datasheet 12.7.1.1.1, page 1058) */
const usb_port_t usb_port = {
    .rhport = 0,
    .num_ep_in = 15,
    .num_ep_out = 15,
};

/*
 * USB_DP and USB_DM are pins of their own (datasheet 1.2.2, page 16), so no resource is claimed. platform_init() sets
 * clk_usb, and TinyUSB takes the controller out of reset and enables the interrupt.
 */
int usb_port_init(
    void)
{
    NVIC_SetPriority(USBCTRL_IRQ_IRQn, USB_IRQ_PRIORITY);
    return 0;
}

/* The serial number that the USB boot loader of the chip shows (datasheet 5.7.2, page 376) */
void usb_port_get_serial(
    char *dst,
    int size)
{
    const uint8_t *id;
    uint32_t words[2];

    platform_get_chip_id(&id);
    memcpy(words, id, sizeof(words));
    tfp_snprintf(dst, size, "%08lX%08lX", (unsigned long) words[1], (unsigned long) words[0]);
}

void USBCTRL_IRQ_Handler(
    void)
{
    tusb_int_handler(usb_port.rhport, true);
}
