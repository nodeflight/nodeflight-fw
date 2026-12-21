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

/**
 * Serial port over USB (CDC ACM), a function of the USB device
 *
 * The terminal is open while the host has configured the device, is not suspended, and has DTR set. VBUS is not sensed,
 * so a removed cable shows as suspend, with DTR still set.
 *
 * Transmission never depends on the host:
 * - Terminal closed: the buffer keeps the newest USB_VCP_TX_BUF_SIZE bytes, and tx_write never blocks.
 * - Terminal open: tx_write waits up to USB_VCP_TX_TIMEOUT_MS for space, and drops the new data if there is none.
 *
 * One task at a time writes, and one task at a time reads.
 */

#include "usb/usb_vcp.h"
#include "usb/usb_device.h"

#include "core/peripheral.h"
#include "core/interface.h"
#include "core/interface_types.h"

#include "FreeRTOS.h"
#include "task.h"

#include "tusb.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Power of two, as the positions wrap at 2^32 */
#define USB_VCP_TX_BUF_SIZE    4096
#define USB_VCP_TX_TIMEOUT_MS  100

#define USB_VCP_NOTIFY_EP_SIZE 8

/* Distinct from the flags of uart.c: a task may use both */
#define USB_VCP_TX_NOTIFY_FLAG 0x04000000
#define USB_VCP_RX_NOTIFY_FLAG 0x08000000

typedef struct usb_vcp_if_s usb_vcp_if_t;

struct usb_vcp_if_s {
    if_serial_t header;
    if_serial_cf_t config;

    /*
     * TX. The positions count bytes since start, modulo 2^32. Protected by critical section:
     * tx_first <= tx_next <= tx_end <= tx_first + USB_VCP_TX_BUF_SIZE
     */
    uint8_t tx_buf[USB_VCP_TX_BUF_SIZE];
    uint32_t tx_first; /* Oldest byte not known to have reached the host */
    uint32_t tx_next;  /* Next byte to pass to TinyUSB */
    uint32_t tx_end;   /* Next byte to write */
    bool tx_stalled;   /* Data has been dropped, and the host has not read since */
    TaskHandle_t tx_task;

    TaskHandle_t rx_task;
};

static int usb_vcp_init(
    if_header_t *iface);

static int usb_vcp_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config);

static int usb_vcp_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes);

static void usb_vcp_tx_wait_done(
    if_serial_t *iface,
    TickType_t timeout);

static int usb_vcp_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    TickType_t timeout);

static void usb_vcp_write_desc(
    uint8_t *desc,
    const usb_function_ids_t *first);

static void usb_vcp_mounted(
    void);

static void usb_vcp_poll(
    void);

/* The single instance, for the callbacks of TinyUSB */
static usb_vcp_if_t *usb_vcp_if = NULL;

PP_TYPE_DECL(usb_vcp, PP_SERIAL, 0, usb_vcp_init, sizeof(usb_vcp_if_t));

static const usb_function_t usb_vcp_function = {
    .name = "NodeFlight serial port",
    .num_itf = 2,
    .num_ep_in = 2,
    .num_ep_out = 1,
    .desc_size = TUD_CDC_DESC_LEN,
    .write_desc = usb_vcp_write_desc,
    .mounted = usb_vcp_mounted,
    .poll = usb_vcp_poll
};

int usb_vcp_init(
    if_header_t *iface)
{
    usb_vcp_if_t *vcp = (usb_vcp_if_t *) iface;

    if (usb_vcp_if != NULL) {
        /* Already created - error */
        return -1;
    }

    vcp->header.configure = usb_vcp_configure;
    vcp->header.tx_write = usb_vcp_tx_write;
    vcp->header.tx_wait_done = usb_vcp_tx_wait_done;
    vcp->header.rx_read = usb_vcp_rx_read;

    vcp->config = (if_serial_cf_t) {
        0
    };

    vcp->tx_first = 0;
    vcp->tx_next = 0;
    vcp->tx_end = 0;
    vcp->tx_stalled = false;
    vcp->tx_task = NULL;
    vcp->rx_task = NULL;

    usb_vcp_if = vcp;
    return usb_device_register(&usb_vcp_function);
}

int usb_vcp_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    usb_vcp_if_t *vcp = (usb_vcp_if_t *) iface;

    /* Baud rate and line inversion do not exist on USB, and the buffers have a fixed size */
    vcp->config = *config;
    return 0;
}

/**
 * Makes space for bytes after tx_end, by removing the oldest data if the terminal is closed
 *
 * @param bytes  At most USB_VCP_TX_BUF_SIZE
 *
 * @return false if there is no space
 */
static bool usb_vcp_tx_reserve(
    usb_vcp_if_t *vcp,
    uint32_t bytes)
{
    TimeOut_t start;
    TickType_t left = pdMS_TO_TICKS(USB_VCP_TX_TIMEOUT_MS);

    vTaskSetTimeOutState(&start);
    for (;;) {
        bool expired = pdFALSE != xTaskCheckForTimeOut(&start, &left);
        uint32_t notify_value;
        uint32_t limit;
        bool reserved;
        bool stalled;

        taskENTER_CRITICAL();
        limit = vcp->tx_end + bytes - USB_VCP_TX_BUF_SIZE;
        if ((int32_t) (limit - vcp->tx_first) > 0 && !tud_cdc_connected()) {
            vcp->tx_first = limit;
            if ((int32_t) (limit - vcp->tx_next) > 0) {
                vcp->tx_next = limit;
            }
        }
        reserved = (int32_t) (limit - vcp->tx_first) <= 0;
        if (!reserved && expired) {
            vcp->tx_stalled = true;
        }
        stalled = vcp->tx_stalled;
        vcp->tx_task = (reserved || stalled) ? NULL : xTaskGetCurrentTaskHandle();
        taskEXIT_CRITICAL();

        if (reserved) {
            return true;
        }
        if (stalled) {
            return false;
        }

        /* Only transmission makes space, so it must not depend on an earlier wakeup */
        usb_device_wakeup();
        xTaskNotifyWait(0, USB_VCP_TX_NOTIFY_FLAG, &notify_value, left);
    }
}

int usb_vcp_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    usb_vcp_if_t *vcp = (usb_vcp_if_t *) iface;
    const uint8_t *src = buf;
    int written;
    int len;

    for (written = 0; written < bytes; written += len) {
        uint32_t offset = vcp->tx_end % USB_VCP_TX_BUF_SIZE;
        uint32_t until_wrap = USB_VCP_TX_BUF_SIZE - offset;

        len = bytes - written;
        if (len > USB_VCP_TX_BUF_SIZE) {
            len = USB_VCP_TX_BUF_SIZE;
        }

        /* A write that fits in the buffer is written as a whole or dropped as a whole */
        if (!usb_vcp_tx_reserve(vcp, len)) {
            break;
        }

        /* No lock needed: the reserved space is not read until tx_end has moved */
        if ((uint32_t) len > until_wrap) {
            memcpy(vcp->tx_buf + offset, src + written, until_wrap);
            memcpy(vcp->tx_buf, src + written + until_wrap, len - until_wrap);
        } else {
            memcpy(vcp->tx_buf + offset, src + written, len);
        }

        taskENTER_CRITICAL();
        vcp->tx_end += len;
        taskEXIT_CRITICAL();

        usb_device_wakeup();
    }
    return written;
}

void usb_vcp_tx_wait_done(
    if_serial_t *iface,
    TickType_t timeout)
{
    usb_vcp_if_t *vcp = (usb_vcp_if_t *) iface;
    TimeOut_t start;

    vTaskSetTimeOutState(&start);
    for (;;) {
        bool expired = pdFALSE != xTaskCheckForTimeOut(&start, &timeout);
        uint32_t notify_value;
        bool done;

        /* With the terminal closed, the data stays in the buffer */
        taskENTER_CRITICAL();
        done = expired || vcp->tx_first == vcp->tx_end || !tud_cdc_connected();
        vcp->tx_task = done ? NULL : xTaskGetCurrentTaskHandle();
        taskEXIT_CRITICAL();

        if (done) {
            return;
        }
        xTaskNotifyWait(0, USB_VCP_TX_NOTIFY_FLAG, &notify_value, timeout);
    }
}

int usb_vcp_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    TickType_t timeout)
{
    usb_vcp_if_t *vcp = (usb_vcp_if_t *) iface;
    TimeOut_t start;
    int out_size = 0;

    vcp->rx_task = xTaskGetCurrentTaskHandle();

    vTaskSetTimeOutState(&start);
    while (tud_cdc_available() == 0 && pdFALSE == xTaskCheckForTimeOut(&start, &timeout)) {
        uint32_t notify_value;
        xTaskNotifyWait(0, USB_VCP_RX_NOTIFY_FLAG, &notify_value, timeout);
    }

    if (!(vcp->config.flags & IF_SERIAL_HAS_FRAME_DELIMITER)) {
        return tud_cdc_read(dst, dst_size);
    }

    while (out_size < dst_size && tud_cdc_read(&dst[out_size], 1) == 1) {
        if (dst[out_size++] == vcp->config.frame_delimiter) {
            break;
        }
    }
    return out_size;
}

/*
 * Functions below run in the USB task
 */

void usb_vcp_write_desc(
    uint8_t *desc,
    const usb_function_ids_t *first)
{
    const uint8_t vcp_desc[TUD_CDC_DESC_LEN] = {
        TUD_CDC_DESCRIPTOR(
            first->itf,
            first->str,
            first->ep_in,
            USB_VCP_NOTIFY_EP_SIZE,
            first->ep_out,
            (uint8_t) (first->ep_in + 1),
            TUD_EPSIZE_BULK_MAX)
    };
    memcpy(desc, vcp_desc, sizeof(vcp_desc));
}

void usb_vcp_mounted(
    void)
{
    /* TinyUSB has discarded the data that a bus reset interrupted. Send it again */
    taskENTER_CRITICAL();
    usb_vcp_if->tx_next = usb_vcp_if->tx_first;
    taskEXIT_CRITICAL();
}

void usb_vcp_poll(
    void)
{
    usb_vcp_if_t *vcp = usb_vcp_if;
    uint8_t packet[CFG_TUD_CDC_TX_BUFSIZE];

    while (tud_cdc_connected()) {
        uint32_t len = tud_cdc_write_available();
        uint32_t offset;

        /* The writer may replace the data as soon as the terminal closes. Copying one packet at a time limits the time
         * with interrupts masked */
        taskENTER_CRITICAL();
        offset = vcp->tx_next % USB_VCP_TX_BUF_SIZE;
        len = tu_min32(len, vcp->tx_end - vcp->tx_next);
        len = tu_min32(len, USB_VCP_TX_BUF_SIZE - offset);
        memcpy(packet, vcp->tx_buf + offset, len);
        vcp->tx_next += len;
        taskEXIT_CRITICAL();

        if (len == 0) {
            break;
        }
        tud_cdc_write(packet, len);
        tud_cdc_write_flush();
    }
}

void tud_cdc_tx_complete_cb(
    uint8_t itf)
{
    usb_vcp_if_t *vcp = usb_vcp_if;
    TaskHandle_t waiting;

    /* The endpoint is idle here. The host has all data passed to TinyUSB, except what is left in its FIFO */
    uint32_t left = CFG_TUD_CDC_TX_BUFSIZE - tud_cdc_write_available();

    taskENTER_CRITICAL();
    uint32_t sent = vcp->tx_next - left;
    /* Behind tx_first if the data has been replaced while the terminal was closed */
    if ((int32_t) (sent - vcp->tx_first) > 0) {
        vcp->tx_first = sent;
    }
    vcp->tx_stalled = false;
    waiting = vcp->tx_task;
    taskEXIT_CRITICAL();

    if (waiting != NULL) {
        xTaskNotify(waiting, USB_VCP_TX_NOTIFY_FLAG, eSetBits);
    }
}

void tud_cdc_line_state_cb(
    uint8_t itf,
    bool dtr,
    bool rts)
{
    /* The next terminal may read, even if the last did not */
    taskENTER_CRITICAL();
    usb_vcp_if->tx_stalled = false;
    taskEXIT_CRITICAL();
}

void tud_cdc_rx_cb(
    uint8_t itf)
{
    usb_vcp_if_t *vcp = usb_vcp_if;

    if (vcp->config.rx_buf_size == 0) {
        /* No receiver. Data left in the FIFO blocks the host, which waits for it to drain when it closes the port */
        tud_cdc_read_flush();
    } else if (vcp->rx_task != NULL) {
        xTaskNotify(vcp->rx_task, USB_VCP_RX_NOTIFY_FLAG, eSetBits);
    }
}
