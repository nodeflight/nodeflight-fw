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
 * Nodeflight control port
 *
 * generic port for system management
 */

#include "core/module.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/config.h"
#include "lib/crc.h"
#include "lib/hdlc.h"
#include "integration/rtos.h"

#include "core/log.h"

#include "module/nfcp/nfcp.h"

#include "module/nfcp/nfcp_cls_mgmt.h"
#include "module/nfcp/nfcp_cls_cap.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define NFCP_IF_BUFFER_SIZE           128

#define NFCP_SERIAL_BAUDRATE          230400

#define NFCP_SESSION_TIMEOUT_MS       5000

#define NFCP_DEBUG                    0
#define NFCP_DEBUG_DISABLE_CRC_CHECK  0

#if NFCP_DEBUG
#pragma message "NFCP_DEBUG defined"
#define D_PRINTLN(...) log_println(__VA_ARGS__);
#else
#define D_PRINTLN(...) do {} while(0)
#endif

/**
 * Disable incoming CRC check. This should never be checked in with 1. Used to simplify testing using a common serial
 * terminal in hex mode.
 */

static int nfcp_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args);

static int nfcp_rx_packet(
    nfcp_t *nfcp,
    uint8_t *buf,
    int size,
    rtos_tick_t tick_end);

static void nfcp_task(
    void *storage);

MD_DECL(nfcp, nfcp_init,
    MD_DECL_ARGS(
        MD_ARG_DECL("serial", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_PERIPHERAL, PP_SERIAL)
    )
);

static const nfcp_cls_t *const nfcp_class[NFCP_MAX_CLASSES] = {
    [NFCP_CLS_MGMT] = &nfcp_cls_mgmt,
    [NFCP_CLS_CAP] = &nfcp_cls_cap
};

static const uint8_t nfcp_abort_sequence[2] = {
    0x7d, 0x7e
};

int nfcp_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    nfcp_t *nfcp;

    nfcp = rtos_malloc(sizeof(nfcp_t));

    nfcp->if_ser = IF_SERIAL(args[0].iface);

    nfcp->if_ser->configure(nfcp->if_ser,
        &(const if_serial_cf_t) {
        .baudrate = NFCP_SERIAL_BAUDRATE,
        .tx_buf_size = NFCP_IF_BUFFER_SIZE,
        .rx_buf_size = NFCP_IF_BUFFER_SIZE,
        .flags = IF_SERIAL_HAS_FRAME_DELIMITER,
        .frame_delimiter = HDLC_FRAME_BOUNDARY
    });

    nfcp->tx_mutex = rtos_recursive_mutex_create();

    RTOS_TASK_MODULE(NFCP, name, &nfcp->task, nfcp_task, nfcp);
    return 0;
}

int nfcp_tx_packet(
    nfcp_t *nfcp,
    uint8_t *buf,
    int len)
{
    uint16_t crc = crc16(buf, len, 0, CRC16_POLY_CCITT);
    buf[len++] = (crc >> 8) & 0xff;
    buf[len++] = (crc >> 0) & 0xff;
    len = hdlc_frame_stuff(buf, len);

    if (0 == nfcp_tx_take(nfcp)) {
        nfcp->if_ser->tx_write(nfcp->if_ser, buf, len);
        nfcp_tx_give(nfcp);
        return 0;
    }
    return -1;
}

int nfcp_tx_abort(
    nfcp_t *nfcp)
{
    if (0 == nfcp_tx_take(nfcp)) {
        nfcp->if_ser->tx_write(nfcp->if_ser, nfcp_abort_sequence, sizeof(nfcp_abort_sequence));
        nfcp_tx_give(nfcp);
        return 0;
    }
    return -1;
}

int nfcp_tx_take(
    nfcp_t *nfcp)
{
    if (rtos_recursive_mutex_take(nfcp->tx_mutex, RTOS_WAIT_FOREVER)) {
        return 0;
    }
    return -1;
}

/**
 * Give TX mutex
 */
void nfcp_tx_give(
    nfcp_t *nfcp)
{
    rtos_recursive_mutex_give(nfcp->tx_mutex);
}

int nfcp_rx_packet(
    nfcp_t *nfcp,
    uint8_t *buf,
    int size,
    rtos_tick_t tick_end)
{
    int len;
    len = 0;

    while (len < size && (len == 0 || buf[len - 1] != HDLC_FRAME_BOUNDARY)) {
        rtos_tick_t diff = tick_end - rtos_tick_count();
        D_PRINTLN("nfcp_rx_packet for %lu ticks", diff);
        if (((int32_t) diff) <= 0) {
            return -1;
        }

        len += nfcp->if_ser->rx_read(nfcp->if_ser, buf + len, size - len, diff);
    }
    len = hdlc_frame_unstuff(buf, len);
    if (len < 2) {
        return -1;
    }
#if NFCP_DEBUG_DISABLE_CRC_CHECK
#pragma message "NFCP_DEBUG_DISABLE_CRC_CHECK is enabled"
    len -= 2;
#else
    uint16_t crc = crc16(buf, len - 2, 0, CRC16_POLY_CCITT);
    len -= 2;
    if (buf[len] != ((crc >> 8) & 0xff) || buf[len + 1] != ((crc >> 0) & 0xff)) {
        return -1;
    }
#endif
    return len;
}

void nfcp_task(
    void *storage)
{
    nfcp_t *nfcp = storage;
    int len;
    nfcp_pkt_hdr_info_t hdr_info;
    /* Read only for a call; cleared, as compilers cannot see that */
    nfcp_pkt_hdr_call_t hdr_call = { 0 };

    int i;

    /* Initialize classes */
    for (i = 0; i < NFCP_MAX_CLASSES; i++) {
        if (nfcp_class[i] != NULL) {
            nfcp->class_storage[i] = nfcp_class[i]->init(nfcp);
        } else {
            nfcp->class_storage[i] = NULL;
        }
    }

    nfcp_reset(nfcp);

    for (;;) {
        len = nfcp_rx_packet(nfcp, nfcp->rx_buffer, NFCP_PACKET_BUFFER_SIZE, nfcp->session_end_time);

        /* Check for timeout */
        if ((int32_t) (rtos_tick_count() - nfcp->session_end_time) >= 0) {
            nfcp_reset(nfcp);
        }

        /* Check incoming packet */
        if (len < 0) {
            D_PRINTLN("Unknown packet");
        } else if (nfcp_pkt_hdr_info_unpack(&hdr_info, nfcp->rx_buffer, len) < 0
                   || (hdr_info.is_call && nfcp_pkt_hdr_call_unpack(&hdr_call, nfcp->rx_buffer, len) < 0)) {
            D_PRINTLN("No header");
        } else {
            uint8_t class = hdr_info.cls;
            uint8_t operation = hdr_info.op;
            bool is_call = hdr_info.is_call != 0;
            bool is_resp = hdr_info.is_resp != 0;
            uint8_t seq_nr = is_call ? hdr_call.seq_nr : 0;
            int header_len = is_call ? NFCP_PKT_HDR_CALL_LEN : NFCP_PKT_HDR_INFO_LEN;

            uint8_t *payload = nfcp->rx_buffer + header_len;
            int payload_len = len - header_len;

            if (class >= NFCP_MAX_CLASSES || nfcp_class[class] == NULL) {
                D_PRINTLN("Unknown class");
                if (0 == nfcp_tx_take(nfcp)) {
                    /* Payload: the header of the rejected packet, in call layout */
                    int resp_len = nfcp_set_header(nfcp->tx_buffer,
                        NFCP_CLS_MGMT,
                        NFCP_CLS_MGMT_OP_INVALID_CLASS,
                        false,
                        false,
                        0);
                    resp_len += nfcp_pkt_hdr_call_pack(&nfcp->tx_buffer[resp_len],
                        NFCP_PKT_HDR_CALL_LEN,
                        &(const nfcp_pkt_hdr_call_t) {
                        .cls = class,
                        .is_call = is_call,
                        .is_resp = is_resp,
                        .op = operation,
                        .seq_nr = seq_nr
                    });
                    nfcp_tx_packet(nfcp, nfcp->tx_buffer, resp_len);
                    nfcp_tx_give(nfcp);
                }
            } else if (operation >= nfcp_class[class]->num_ops
                       || nfcp_class[class]->ops[operation].handler == NULL
                       || (is_call && !nfcp_class[class]->ops[operation].handle_call)
                       || (!is_call && !nfcp_class[class]->ops[operation].handle_info)
            ) {
                D_PRINTLN("Unknown operation");
                if (0 == nfcp_tx_take(nfcp)) {
                    /* Payload: the header of the rejected packet, in call layout */
                    int resp_len = nfcp_set_header(nfcp->tx_buffer,
                        NFCP_CLS_MGMT,
                        NFCP_CLS_MGMT_OP_INVALID_OPERATION,
                        false,
                        false,
                        0);
                    resp_len += nfcp_pkt_hdr_call_pack(&nfcp->tx_buffer[resp_len],
                        NFCP_PKT_HDR_CALL_LEN,
                        &(const nfcp_pkt_hdr_call_t) {
                        .cls = class,
                        .is_call = is_call,
                        .is_resp = is_resp,
                        .op = operation,
                        .seq_nr = seq_nr
                    });
                    nfcp_tx_packet(nfcp, nfcp->tx_buffer, resp_len);
                    nfcp_tx_give(nfcp);
                }
            } else {
                /* Valid request */
                D_PRINTLN("Valid packet class=%u op=%u call=%d resp=%d len=%d",
                    class,
                    operation,
                    is_call,
                    is_resp,
                    payload_len);

                nfcp_class[class]->ops[operation].handler(nfcp,
                    nfcp->class_storage[class],
                    is_call,
                    seq_nr,
                    payload,
                    payload_len);
            }
        }
    }
}

void nfcp_reset(
    nfcp_t *nfcp)
{
    int i;
    nfcp_refresh_session(nfcp);
    for (i = 0; i < NFCP_MAX_CLASSES; i++) {
        if (nfcp_class[i] != NULL) {
            nfcp_class[i]->reset(nfcp, nfcp->class_storage[i]);
        }
    }

    /* Always put the receiver into a known state upon reset */
    nfcp_tx_abort(nfcp);
}

void nfcp_refresh_session(
    nfcp_t *nfcp)
{
    nfcp->session_end_time = rtos_tick_count() + rtos_ms_to_ticks(NFCP_SESSION_TIMEOUT_MS);
}
