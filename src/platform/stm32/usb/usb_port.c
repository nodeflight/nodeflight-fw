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

#include "core/usb_port.h"

#include "core/interface.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "platform/stm32/resource/gpio.h"

#include "stm32.h"

#include "tinyprintf.h"
#include "tusb.h"

#include <stddef.h>

/* Below the other peripherals: USB tolerates latency. Must be at least the max syscall priority of FreeRTOS */
#define USB_IRQ_PRIORITY 12

#define USB_PIN_ALTERNATE 10

/*
 * Endpoints of OTG_FS beside EP0: 3 on the F405 and F411, 5 on the F446 and the F7 (RM0090 rev 23, 34.2.3, page
 * 1230; RM0383 rev 4, 22.2.3, page 665; RM0390 rev 9, table 221, page 1066; RM0431 rev 5, table 226, page 1172).
 * The device header of the F4 gives the count with EP0; that of the F7 has no such macro.
 */
#if defined(USB_OTG_FS_MAX_IN_ENDPOINTS)
#define USB_PORT_NUM_EP_IN  (USB_OTG_FS_MAX_IN_ENDPOINTS - 1)
#define USB_PORT_NUM_EP_OUT (USB_OTG_FS_MAX_OUT_ENDPOINTS - 1)
#else
#define USB_PORT_NUM_EP_IN  5
#define USB_PORT_NUM_EP_OUT 5
#endif

/* OTG_FS, the controller with a full speed PHY on chip. Its clock is CK48M */
const usb_port_t usb_port = {
    .rhport = 0,
    .num_ep_in = USB_PORT_NUM_EP_IN,
    .num_ep_out = USB_PORT_NUM_EP_OUT,
};

/* pin_a11 and pin_a12: members 11 and 12 of port a, the first unit of 16 pins of the STM32 families */
static const pp_inst_rs_t usb_port_pins[] = {
    {.attr = USB_PIN_ALTERNATE, .num = 11, .kind = RS_TYPE_PIN, .arg_nr = 0}, /* DM */
    {.attr = USB_PIN_ALTERNATE, .num = 12, .kind = RS_TYPE_PIN, .arg_nr = 1}  /* DP */
};

#define USB_PORT_NUM_PINS (sizeof(usb_port_pins) / sizeof(usb_port_pins[0]))

int usb_port_init(
    void)
{
    unsigned int i;

    for (i = 0; i < USB_PORT_NUM_PINS; i++) {
        const if_rs_t pin = {
            .opt = &usb_port_pins[i],
        };
        if (!rs_allocate(pp_get_rs_id(pin.opt))) {
            return -1;
        }
        gpio_configure_alternative(&pin, LL_GPIO_PULL_NO);
    }

    /* TinyUSB enables the interrupt */
    NVIC_SetPriority(OTG_FS_IRQn, USB_IRQ_PRIORITY);
    return 0;
}

void usb_port_get_serial(
    char *dst,
    int size)
{
    tfp_snprintf(
        dst,
        size,
        "%08lX%08lX%08lX",
        (unsigned long) LL_GetUID_Word2(),
        (unsigned long) LL_GetUID_Word1(),
        (unsigned long) LL_GetUID_Word0());
}

void OTG_FS_IRQHandler(
    void)
{
    tusb_int_handler(usb_port.rhport, true);
}
