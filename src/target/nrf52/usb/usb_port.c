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

#include "nrf.h"

#include "tinyprintf.h"
#include "tusb.h"

#include <stdbool.h>

/* All pages are of the nRF52840 Product Specification v1.7 */

/*
 * Below the other peripherals: USB tolerates latency. Must be at least the max syscall priority of FreeRTOS. The power
 * events have the same priority: they and the USBD interrupt change the same state of the driver.
 */
#define USB_IRQ_PRIORITY 6

/* Of the driver, dcd_nrf5x.c, which declares it in no header */
void tusb_hal_nrf_power_event(uint32_t event);

/* The values of the driver */
enum {
    USB_PORT_EVENT_DETECTED = 0,
    USB_PORT_EVENT_REMOVED = 1,
    USB_PORT_EVENT_READY = 2
};

/* The last event that the driver got */
typedef enum {
    USB_PORT_POWER_REMOVED = 0,
    USB_PORT_POWER_DETECTED,
    USB_PORT_POWER_READY
} usb_port_power_t;

/* Endpoints 1 to 7 of each direction, beside EP0 (6.35.10, page 543). The isochronous endpoint 8 is not counted */
const usb_port_t usb_port = {
    .rhport = 0,
    .num_ep_in = 7,
    .num_ep_out = 7,
};

/* Used by CLOCK_POWER_IRQHandler() only */
static usb_port_power_t usb_port_power;

/*
 * D+ and D- are dedicated pins (6.35.3, page 535), so there is nothing to claim.
 *
 * The power events wait for tusb_init(), which runs later: the driver connects to the host at the event "ready", and
 * queues an event for the stack at "removed". The last step of tusb_init() enables the USBD interrupt. It is pending
 * from here on, so USBD_IRQHandler() runs at that moment and enables the power interrupt. That one is pending too, and
 * takes the state of a cable that has been there since before.
 */
int usb_port_init(
    void)
{
    NVIC_SetPriority(USBD_IRQn, USB_IRQ_PRIORITY);
    NVIC_SetPriority(CLOCK_POWER_IRQn, USB_IRQ_PRIORITY);

    NRF_POWER->INTENSET = POWER_INTENSET_USBDETECTED_Msk | POWER_INTENSET_USBREMOVED_Msk | POWER_INTENSET_USBPWRRDY_Msk;

    NVIC_SetPendingIRQ(CLOCK_POWER_IRQn);
    NVIC_SetPendingIRQ(USBD_IRQn);
    return 0;
}

void usb_port_get_serial(
    char *dst,
    int size)
{
    /* The most significant word first (4.4.1.3, page 33) */
    tfp_snprintf(dst, size, "%08lX%08lX", (unsigned long) NRF_FICR->DEVICEID[1], (unsigned long) NRF_FICR->DEVICEID[0]);
}

void USBD_IRQHandler(
    void)
{
    tusb_int_handler(usb_port.rhport, true);

    /* Takes effect at the first interrupt only, see usb_port_init(). Cheaper than a test for it */
    NVIC_EnableIRQ(CLOCK_POWER_IRQn);
}

static void usb_port_power_set(
    usb_port_power_t power,
    uint32_t event)
{
    usb_port_power = power;
    tusb_hal_nrf_power_event(event);
}

/*
 * Brings the driver to the state of the supply. The events only tell that USBREGSTATUS changed: they are cleared before
 * it is read, so a later change raises the interrupt again, and an event of a change that is already handled finds
 * nothing to do. The driver gets each event once, in the order detected, ready, removed: a second "ready" would wait
 * forever for a flag that the first one cleared, once the stack has disconnected.
 *
 * USBREMOVED counts by itself: after a short interruption, USBREGSTATUS shows the supply again.
 */
void CLOCK_POWER_IRQHandler(
    void)
{
    bool removed = false;

    NRF_POWER->EVENTS_USBDETECTED = 0;
    NRF_POWER->EVENTS_USBPWRRDY = 0;
    /* Cleared only when seen: one that comes after the test stays for the next interrupt */
    if (NRF_POWER->EVENTS_USBREMOVED != 0) {
        NRF_POWER->EVENTS_USBREMOVED = 0;
        removed = true;
    }

    if ((NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk) == 0) {
        removed = true;
    }

    if (removed && usb_port_power != USB_PORT_POWER_REMOVED) {
        usb_port_power_set(USB_PORT_POWER_REMOVED, USB_PORT_EVENT_REMOVED);
    }

    if (usb_port_power == USB_PORT_POWER_REMOVED &&
        (NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk) != 0) {
        /*
         * The driver skips "detected" while ENABLE reads 1, which it does for a time after "removed" (6.35.13.41, page
         * 565)
         */
        while (NRF_USBD->ENABLE != 0) {
        }
        /* Enables the USBD, and with it the regulator, which is ready after about 1 ms (5.3.8.6, page 85) */
        usb_port_power_set(USB_PORT_POWER_DETECTED, USB_PORT_EVENT_DETECTED);
    }

    if (usb_port_power == USB_PORT_POWER_DETECTED &&
        (NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_OUTPUTRDY_Msk) != 0) {
        /*
         * The driver skips "ready" if USBPULLUP is set, which tud_connect() does also without a cable. The register is
         * accessible once the USBD is ready (6.35.12, page 547). The driver waits for the same flag and clears it.
         */
        while ((NRF_USBD->EVENTCAUSE & USBD_EVENTCAUSE_READY_Msk) == 0) {
        }
        NRF_USBD->USBPULLUP = 0;
        usb_port_power_set(USB_PORT_POWER_READY, USB_PORT_EVENT_READY);
    }
}
