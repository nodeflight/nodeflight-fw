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

#include "usb/usb_device.h"
#include "usb/usb_port.h"

#include "core/config.h"
#include "core/log.h"

#include "integration/rtos.h"

#include "FreeRTOS.h"
#include "task.h"

#include "tusb.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#define USB_MAX_FUNCTIONS    4
#define USB_CONFIG_DESC_SIZE 256
#define USB_STRING_MAX_LEN   32

/* Test ID of pid.codes. Not allowed in products */
#define USB_VENDOR_ID        0x1209
#define USB_PRODUCT_ID       0x0001

#define USB_DEVICE_RELEASE   0x0100
#define USB_MAX_POWER_MA     100

#define USB_NOTIFY_EVENT     0x00000001
#define USB_NOTIFY_WAKEUP    0x00000002
#define USB_NOTIFY_RECONNECT 0x00000004

enum {
    USB_STR_LANGUAGE = 0,
    USB_STR_MANUFACTURER,
    USB_STR_PRODUCT,
    USB_STR_SERIAL,
    USB_STR_FUNCTIONS /* First of the functions, must be last */
};

static void usb_device_task(
    void *storage);

/* Written by usb_device_register() only */
static const usb_function_t *usb_functions[USB_MAX_FUNCTIONS];
static volatile int usb_num_functions;
static rtos_task_t *usb_task;

/* Valid while the device is connected */
static uint8_t usb_config_desc[USB_CONFIG_DESC_SIZE];

static const tusb_desc_device_t usb_device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    /* Required for functions of several interfaces, grouped by interface association descriptors */
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VENDOR_ID,
    .idProduct = USB_PRODUCT_ID,
    .bcdDevice = USB_DEVICE_RELEASE,
    .iManufacturer = USB_STR_MANUFACTURER,
    .iProduct = USB_STR_PRODUCT,
    .iSerialNumber = USB_STR_SERIAL,
    .bNumConfigurations = 1,
};

int usb_device_register(
    const usb_function_t *function)
{
    int num_itf = function->num_itf;
    int num_ep_in = function->num_ep_in;
    int num_ep_out = function->num_ep_out;
    int desc_size = TUD_CONFIG_DESC_LEN + function->desc_size;
    int i;

    for (i = 0; i < usb_num_functions; i++) {
        num_itf += usb_functions[i]->num_itf;
        num_ep_in += usb_functions[i]->num_ep_in;
        num_ep_out += usb_functions[i]->num_ep_out;
        desc_size += usb_functions[i]->desc_size;
    }

    if (usb_num_functions >= USB_MAX_FUNCTIONS) {
        cf_error("USB funcs >%d", USB_MAX_FUNCTIONS);
        return -1;
    }
    if (num_itf > CFG_TUD_INTERFACE_MAX) {
        cf_error("USB itfs >%d", CFG_TUD_INTERFACE_MAX);
        return -1;
    }
    if (num_ep_in > usb_port.num_ep_in) {
        cf_error("USB IN eps >%d", (int) usb_port.num_ep_in);
        return -1;
    }
    if (num_ep_out > usb_port.num_ep_out) {
        cf_error("USB OUT eps >%d", (int) usb_port.num_ep_out);
        return -1;
    }
    if (desc_size > USB_CONFIG_DESC_SIZE) {
        cf_error("USB desc >%d", USB_CONFIG_DESC_SIZE);
        return -1;
    }

    if (usb_task == NULL && usb_port_init() < 0) {
        cf_error("USB pins busy");
        return -1;
    }

    /* The USB task reads the list at any time */
    taskENTER_CRITICAL();
    usb_functions[usb_num_functions] = function;
    usb_num_functions++;
    taskEXIT_CRITICAL();

    if (usb_task == NULL) {
        RTOS_TASK_SYSTEM(USB, &usb_task, usb_device_task, NULL);
    } else {
        usb_device_reconnect();
    }
    return 0;
}

void usb_device_reconnect(
    void)
{
    rtos_task_notify(usb_task, RTOS_NOTIFY_EVENT, USB_NOTIFY_RECONNECT);
}

void usb_device_wakeup(
    void)
{
    rtos_task_notify(usb_task, RTOS_NOTIFY_EVENT, USB_NOTIFY_WAKEUP);
}

static void usb_device_build_config(
    void)
{
    uint8_t *desc = usb_config_desc + TUD_CONFIG_DESC_LEN;
    usb_function_ids_t next = {
        .itf = 0,
        .ep_in = TUSB_DIR_IN_MASK | 1,
        .ep_out = 1,
        .str = USB_STR_FUNCTIONS,
    };
    int i;

    for (i = 0; i < usb_num_functions; i++) {
        const usb_function_t *function = usb_functions[i];
        function->write_desc(function, desc, &next);
        desc += function->desc_size;
        next.itf += function->num_itf;
        next.ep_in += function->num_ep_in;
        next.ep_out += function->num_ep_out;
        next.str++;
    }

    const uint8_t header[TUD_CONFIG_DESC_LEN] = {
        TUD_CONFIG_DESCRIPTOR(1, next.itf, 0, desc - usb_config_desc, 0, USB_MAX_POWER_MA)
    };
    memcpy(usb_config_desc, header, sizeof(header));
}

static void usb_device_connect(
    void)
{
    const tusb_rhport_init_t init = {
        .role = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_FULL,
    };

    usb_device_build_config();

    if (tud_inited()) {
        tud_connect();
        return;
    }

    /* Also connects */
    if (!tusb_init(usb_port.rhport, &init)) {
        log_println("[usb error]: Cannot start USB device");
    }
}

/**
 * Handles USB events until a wakeup or the timeout
 *
 * @return true if a reconnect has been requested
 */
static bool usb_device_run(
    TickType_t timeout)
{
    uint32_t flags = 0;
    int i;

    rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &flags, timeout);

    tud_task_ext(0, false);
    for (i = 0; i < usb_num_functions; i++) {
        if (usb_functions[i]->poll != NULL) {
            usb_functions[i]->poll(usb_functions[i]);
        }
    }
    return (flags & USB_NOTIFY_RECONNECT) != 0;
}

static void usb_device_wait_registrations(
    void)
{
    TimeOut_t start;
    TickType_t left = pdMS_TO_TICKS(USB_DEVICE_CONNECT_DELAY_MS);

    vTaskSetTimeOutState(&start);
    while (pdFALSE == xTaskCheckForTimeOut(&start, &left)) {
        if (usb_device_run(left)) {
            left = pdMS_TO_TICKS(USB_DEVICE_CONNECT_DELAY_MS);
            vTaskSetTimeOutState(&start);
        }
    }
}

static void usb_device_task(
    void *storage)
{
    for (;;) {
        usb_device_wait_registrations();
        usb_device_connect();
        while (!usb_device_run(portMAX_DELAY)) {
        }
        tud_disconnect();
    }
}

/*
 * Callbacks of TinyUSB
 */

void tud_event_hook_cb(
    uint8_t rhport,
    uint32_t eventid,
    bool in_isr)
{
    if (in_isr) {
        rtos_task_notify_from_isr(usb_task, RTOS_NOTIFY_EVENT, USB_NOTIFY_EVENT);
    } else {
        rtos_task_notify(usb_task, RTOS_NOTIFY_EVENT, USB_NOTIFY_EVENT);
    }
}

void tud_mount_cb(
    void)
{
    int i;
    for (i = 0; i < usb_num_functions; i++) {
        if (usb_functions[i]->mounted != NULL) {
            usb_functions[i]->mounted(usb_functions[i]);
        }
    }
}

static void usb_device_stopped(
    void)
{
    int i;
    for (i = 0; i < usb_num_functions; i++) {
        if (usb_functions[i]->stopped != NULL) {
            usb_functions[i]->stopped(usb_functions[i]);
        }
    }
}

/* Also called at an unplug */
void tud_umount_cb(
    void)
{
    usb_device_stopped();
}

/* A port without VBUS sensing sees an unplug as a suspend: the bus idles */
void tud_suspend_cb(
    bool remote_wakeup_en)
{
    usb_device_stopped();
}

const uint8_t *tud_descriptor_device_cb(
    void)
{
    return (const uint8_t *) &usb_device_desc;
}

const uint8_t *tud_descriptor_configuration_cb(
    uint8_t index)
{
    return usb_config_desc;
}

const uint16_t *tud_descriptor_string_cb(
    uint8_t index,
    uint16_t langid)
{
    /* Remains valid until the next request, as TinyUSB requires */
    static uint16_t desc[1 + USB_STRING_MAX_LEN];
    char serial[USB_STRING_MAX_LEN + 1];
    const char *str;
    int len;

    switch (index) {
    case USB_STR_LANGUAGE:
        desc[0] = (TUSB_DESC_STRING << 8) | 4;
        desc[1] = 0x0409; /* English */
        return desc;

    case USB_STR_MANUFACTURER:
        str = "NodeFlight";
        break;

    case USB_STR_PRODUCT:
        str = NF_TARGET;
        break;

    case USB_STR_SERIAL:
        usb_port_get_serial(serial, sizeof(serial));
        str = serial;
        break;

    default:
        if (index - USB_STR_FUNCTIONS >= usb_num_functions) {
            return NULL;
        }
        str = usb_functions[index - USB_STR_FUNCTIONS]->name;
        break;
    }

    for (len = 0; len < USB_STRING_MAX_LEN && str[len] != '\0'; len++) {
        desc[1 + len] = (uint8_t) str[len];
    }
    desc[0] = (TUSB_DESC_STRING << 8) | (2 * len + 2);
    return desc;
}
