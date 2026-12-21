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

#include "core/interface.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "platform/stm32/resource/gpio.h"

#include "stm32.h"

#include "tinyprintf.h"
#include "tusb.h"

#include <stddef.h>

/* Below the other peripherals: USB tolerates latency. Must be at least the max syscall priority of FreeRTOS */
#define USB_IRQ_PRIORITY  12

#define USB_PIN_ALTERNATE 10

/* OTG_FS, the controller with a full speed PHY on chip. Its clock is CK48M */
const usb_port_t usb_port = {
    .rhport = 0,
    .num_ep_in = 5,
    .num_ep_out = 5
};

static const pp_inst_rs_t usb_port_pins[] = {
    PP_INST_RS(0, pin_a11, USB_PIN_ALTERNATE), /* DM */
    PP_INST_RS(1, pin_a12, USB_PIN_ALTERNATE)  /* DP */
};

#define USB_PORT_NUM_PINS (sizeof(usb_port_pins) / sizeof(usb_port_pins[0]))

int usb_port_init(
    void)
{
    unsigned int i;

    for (i = 0; i < USB_PORT_NUM_PINS; i++) {
        const if_rs_t pin = {
            .decl = rs_get_by_tag(usb_port_pins[i].tag),
            .inst = &usb_port_pins[i]
        };
        if (pin.decl == NULL || !rs_allocate(pin.decl)) {
            return -1;
        }
        gpio_configure_alternative(&pin);
    }

    /* TinyUSB enables the interrupt */
    NVIC_SetPriority(OTG_FS_IRQn, USB_IRQ_PRIORITY);
    return 0;
}

void usb_port_get_serial(
    char *dst,
    int size)
{
    tfp_snprintf(dst, size, "%08lX%08lX%08lX",
        (unsigned long) LL_GetUID_Word2(),
        (unsigned long) LL_GetUID_Word1(),
        (unsigned long) LL_GetUID_Word0());
}

void OTG_FS_IRQHandler(
    void)
{
    tusb_int_handler(usb_port.rhport, true);
}
