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
#include "core/link.h"
#include "lib/hdlc.h"
#include "integration/rtos.h"

#include "core/log.h"
#include "management/nfcp/nfcp_md.h"

#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_frame.h"

#include "management/nfcp/nfcp_cls_mgmt.h"
#include "management/nfcp/nfcp_cls_cap.h"
#include "management/nfcp/nfcp_cls_file.h"
#include "management/nfcp/nfcp_cls_monitor.h"
#include "management/nfcp/nfcp_cls_param.h"
#include "management/nfcp/nfcp_cls_sim.h"
#include "management/nfcp/nfcp_cls_state.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#define NFCP_IF_BUFFER_SIZE 128

#define NFCP_SERIAL_BAUDRATE 230400

#define NFCP_SESSION_TIMEOUT_MS 5000

#define NFCP_DEBUG 0

#if NFCP_DEBUG
#pragma message "NFCP_DEBUG defined"
#define D_PRINTLN(...) log_println(__VA_ARGS__);
#else
#define D_PRINTLN(...) \
    do {               \
    } while (0)
#endif

static int nfcp_rx_packet(
    nfcp_t *nfcp,
    uint8_t *buf,
    int size,
    rtos_tick_t tick_end);

static void nfcp_task(void *storage);

static const nfcp_cls_t *const nfcp_class[NFCP_MAX_CLASSES] = {
    [NFCP_CLS_MGMT] = &nfcp_cls_mgmt,
    [NFCP_CLS_CAP] = &nfcp_cls_cap,
    [NFCP_CLS_FILE] = &nfcp_cls_file,
    [NFCP_CLS_MONITOR] = &nfcp_cls_monitor,
    [NFCP_CLS_STATE] = &nfcp_cls_state,
    [NFCP_CLS_PARAM] = &nfcp_cls_param,
#ifdef NFCP_SIM
    [NFCP_CLS_SIM] = &nfcp_cls_sim,
#endif
};

static const uint8_t nfcp_abort_sequence[2] = {0x7d, 0x7e};

typedef struct nfcp_storage_s {
    nfcp_t nfcp;
    nfcp_cls_mgmt_t mgmt;
    nfcp_cls_file_t file;
#ifdef NFCP_SIM
    nfcp_cls_sim_t sim;
#endif
} nfcp_storage_t;

MD_STORAGE(nfcp, nfcp_storage_t);

int nfcp_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    nfcp_storage_t *instance = storage;
    nfcp_t *nfcp = &instance->nfcp;
    int i;

    /* Before the task starts, which reads it */
    if (lk_request(args[NFCP_ARG_PROHIBIT_WRITE].name, LK_TYPE_BOOL, (const void **) &nfcp->prohibit_write) < 0) {
        return -1;
    }

    nfcp->if_ser = IF_SERIAL(args[NFCP_ARG_SERIAL].iface);

    if (if_serial_configure(
            nfcp->if_ser,
            &(const if_serial_cf_t) {
                .baudrate = NFCP_SERIAL_BAUDRATE,
                .tx_buf_size = NFCP_IF_BUFFER_SIZE,
                .rx_buf_size = NFCP_IF_BUFFER_SIZE,
                .flags = IF_SERIAL_HAS_FRAME_DELIMITER,
                .frame_delimiter = HDLC_FRAME_BOUNDARY,
            }) != 0) {
        /* The load goes on: another NFCP port or the log can still reach the board */
        log_synced_println("[nfcp error]: Cannot configure serial port");
        return 0;
    }

    if (rtos_recursive_mutex_init(&nfcp->tx_mutex) < 0) {
        return -1;
    }

    nfcp->class_storage[NFCP_CLS_MGMT] = &instance->mgmt;
    nfcp->class_storage[NFCP_CLS_FILE] = &instance->file;
#ifdef NFCP_SIM
    nfcp->class_storage[NFCP_CLS_SIM] = &instance->sim;
#endif
    for (i = 0; i < NFCP_MAX_CLASSES; i++) {
        if (nfcp_class[i] != NULL && nfcp_class[i]->init(nfcp, nfcp->class_storage[i]) < 0) {
            return -1;
        }
    }

    return RTOS_TASK_MODULE(NFCP, name, &nfcp->task, &nfcp->task_stack, nfcp_task, nfcp);
}

int nfcp_tx_packet(
    nfcp_t *nfcp,
    uint8_t *buf,
    int len)
{
    nfcp_pkt_hdr_info_t hdr;

    /* Before the encoding, which works in place */
    if (nfcp_pkt_hdr_info_unpack(&hdr, buf, len) >= 0 && hdr.is_call && hdr.is_resp && len <= NFCP_MAX_PACKET_LENGTH) {
        memcpy(nfcp->last_reply, buf, (size_t) len);
        nfcp->last_reply_len = (uint8_t) len;
    }

    len = nfcp_frame_encode(buf, len);

    if (0 == nfcp_tx_take(nfcp)) {
        if_serial_tx_write(nfcp->if_ser, buf, len);
        nfcp_tx_give(nfcp);
        return 0;
    }
    return -1;
}

int nfcp_tx_abort(
    nfcp_t *nfcp)
{
    if (0 == nfcp_tx_take(nfcp)) {
        if_serial_tx_write(nfcp->if_ser, nfcp_abort_sequence, sizeof(nfcp_abort_sequence));
        nfcp_tx_give(nfcp);
        return 0;
    }
    return -1;
}

int nfcp_tx_take(
    nfcp_t *nfcp)
{
    if (rtos_recursive_mutex_take(&nfcp->tx_mutex, RTOS_WAIT_FOREVER)) {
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
    rtos_recursive_mutex_give(&nfcp->tx_mutex);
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

        len += if_serial_rx_read(nfcp->if_ser, buf + len, size - len, diff);
    }
    return nfcp_frame_decode(buf, len);
}

/**
 * Sends the stored reply if the call of len bytes in rx_buffer equals the previous one
 *
 * @return false if the call is another one, or has no stored reply
 */
static bool nfcp_send_stored(
    nfcp_t *nfcp,
    int len)
{
    if (nfcp->last_reply_len == 0 || len != nfcp->last_request_len ||
        memcmp(nfcp->rx_buffer, nfcp->last_request, (size_t) len) != 0) {
        return false;
    }
    if (0 == nfcp_tx_take(nfcp)) {
        memcpy(nfcp->tx_buffer, nfcp->last_reply, nfcp->last_reply_len);
        nfcp_tx_packet(nfcp, nfcp->tx_buffer, nfcp->last_reply_len);
        nfcp_tx_give(nfcp);
    }
    return true;
}

/**
 * Stores the call of len bytes in rx_buffer as the last request, without a reply until one is sent
 */
static void nfcp_store_request(
    nfcp_t *nfcp,
    int len)
{
    nfcp->last_reply_len = 0;
    memcpy(nfcp->last_request, nfcp->rx_buffer, (size_t) len);
    nfcp->last_request_len = (uint8_t) len;
}

void nfcp_handle_packet(
    nfcp_t *nfcp,
    int len)
{
    nfcp_pkt_hdr_info_t hdr_info;
    /* Read only for a call; cleared, as compilers cannot see that */
    nfcp_pkt_hdr_call_t hdr_call = {0};

    /* The buffer also holds the escapes of a frame, so a packet above the maximum can arrive whole */
    if (len > NFCP_MAX_PACKET_LENGTH) {
        D_PRINTLN("Oversize packet");
        return;
    }

    if (nfcp_pkt_hdr_info_unpack(&hdr_info, nfcp->rx_buffer, len) < 0 ||
        (hdr_info.is_call && nfcp_pkt_hdr_call_unpack(&hdr_call, nfcp->rx_buffer, len) < 0)) {
        D_PRINTLN("No header");
        return;
    }

    uint8_t class = hdr_info.cls;
    uint8_t operation = hdr_info.op;
    bool is_call = hdr_info.is_call != 0;
    bool is_resp = hdr_info.is_resp != 0;
    uint8_t seq_nr = is_call ? hdr_call.seq_nr : 0;
    int header_len = is_call ? NFCP_PKT_HDR_CALL_LEN : NFCP_PKT_HDR_INFO_LEN;

    uint8_t *payload = nfcp->rx_buffer + header_len;
    int payload_len = len - header_len;

    if (is_call) {
        if (nfcp_send_stored(nfcp, len)) {
            if (class == NFCP_CLS_MGMT && operation == NFCP_CLS_MGMT_OP_SESSION_ID) {
                /* The session of the stored reply is still open, as its end clears the reply */
                nfcp_refresh_session(nfcp);
            }
            return;
        }
        nfcp_store_request(nfcp, len);
    }

    if (class >= NFCP_MAX_CLASSES || nfcp_class[class] == NULL) {
        D_PRINTLN("Unknown class");
        if (0 == nfcp_tx_take(nfcp)) {
            /* Payload: the header of the rejected packet, in call layout */
            int resp_len = nfcp_set_header(
                nfcp->tx_buffer, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_INVALID_CLASS, false, false, 0);
            resp_len += nfcp_pkt_hdr_call_pack(
                &nfcp->tx_buffer[resp_len],
                NFCP_PACKET_BUFFER_SIZE - resp_len,
                &(const nfcp_pkt_hdr_call_t) {
                    .cls = class,
                    .is_call = is_call,
                    .is_resp = is_resp,
                    .op = operation,
                    .seq_nr = seq_nr,
                });
            nfcp_tx_packet(nfcp, nfcp->tx_buffer, resp_len);
            nfcp_tx_give(nfcp);
        }
    } else if (
        operation >= nfcp_class[class]->num_ops || nfcp_class[class]->ops[operation].handler == NULL ||
        (is_call && !nfcp_class[class]->ops[operation].handle_call) ||
        (!is_call && !nfcp_class[class]->ops[operation].handle_info)) {
        D_PRINTLN("Unknown operation");
        if (0 == nfcp_tx_take(nfcp)) {
            /* Payload: the header of the rejected packet, in call layout */
            int resp_len = nfcp_set_header(
                nfcp->tx_buffer, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_INVALID_OPERATION, false, false, 0);
            resp_len += nfcp_pkt_hdr_call_pack(
                &nfcp->tx_buffer[resp_len],
                NFCP_PACKET_BUFFER_SIZE - resp_len,
                &(const nfcp_pkt_hdr_call_t) {
                    .cls = class,
                    .is_call = is_call,
                    .is_resp = is_resp,
                    .op = operation,
                    .seq_nr = seq_nr,
                });
            nfcp_tx_packet(nfcp, nfcp->tx_buffer, resp_len);
            nfcp_tx_give(nfcp);
        }
    } else {
        /* Valid request */
        D_PRINTLN(
            "Valid packet class=%u op=%u call=%d resp=%d len=%d", class, operation, is_call, is_resp, payload_len);

        nfcp_class[class]->ops[operation].handler(
            nfcp, nfcp->class_storage[class], is_call, seq_nr, payload, payload_len);
    }
}

void nfcp_task(
    void *storage)
{
    nfcp_t *nfcp = storage;
    int len;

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
        } else {
            nfcp_handle_packet(nfcp, len);
        }
    }
}

void nfcp_reset(
    nfcp_t *nfcp)
{
    int i;
    nfcp_refresh_session(nfcp);
    nfcp->last_reply_len = 0;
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
