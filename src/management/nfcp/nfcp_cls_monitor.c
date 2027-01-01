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

/*
 * The class MONITOR of docs/nfcp-specification.md section 7.4: streams of values, from the monitors of the
 * configuration (nfcp_monitor.h). Every operation is a request, answered from the status byte on; the frames come from
 * the task of each monitor.
 *
 * While the configuration loads, every request gets BUSY: the loader still adds monitors, schedules and outputs.
 */

#include "management/nfcp/nfcp_cls_monitor.h"
#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_cls_mgmt.h"
#include "management/nfcp/nfcp_cls_monitor_pkt.h"
#include "management/nfcp/nfcp_monitor.h"

#include "core/identity.h"
#include "core/link.h"
#include "core/scheduler.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Room for the payload of a response, after its header */
#define NFCP_CLS_MONITOR_PAYLOAD_SIZE (NFCP_MAX_PACKET_LENGTH - NFCP_PKT_HDR_CALL_LEN)

/* A name of a request with a terminator; every name that fits a packet fits */
typedef char nfcp_cls_monitor_name_t[NFCP_MAX_PACKET_LENGTH];

/**
 * Writes the payload of a response from the status byte on
 *
 * @param dst room for NFCP_CLS_MONITOR_PAYLOAD_SIZE bytes
 * @return the length of the payload
 */
typedef int (*nfcp_cls_monitor_build_t)(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len);

static int nfcp_cls_monitor_init(
    nfcp_t *nfcp,
    void *cls_storage)
{
    return 0;
}

static void nfcp_cls_monitor_reset(
    nfcp_t *nfcp,
    void *cls_storage)
{
    nfcp_monitor_stop_all(nfcp);
}

/**
 * Writes a response of the status byte alone
 */
static int nfcp_cls_monitor_status(
    uint8_t *dst,
    nfcp_status_t status)
{
    return nfcp_cls_monitor_pkt_status_pack(
        dst,
        NFCP_CLS_MONITOR_PAYLOAD_SIZE,
        &(const nfcp_cls_monitor_pkt_status_t) {
            .status = status,
        });
}

/**
 * Copies a name tail with a terminator
 *
 * @return false for a name that holds a 0x00, which would end it early and match a shorter one
 */
static bool nfcp_cls_monitor_name(
    nfcp_cls_monitor_name_t dst,
    const char *name,
    uint16_t len)
{
    memcpy(dst, name, len);
    dst[len] = '\0';
    return strlen(dst) == len;
}

/**
 * Finds the monitor of a request that needs a session
 *
 * @return OK, NO_SESSION or NOT_FOUND
 */
static nfcp_status_t nfcp_cls_monitor_find(
    nfcp_t *nfcp,
    uint8_t index,
    nfcp_monitor_t **monitor)
{
    if (!nfcp_cls_mgmt_has_session(nfcp)) {
        return NFCP_STATUS_NO_SESSION;
    }
    *monitor = nfcp_monitor_get_by_index(index);
    return (*monitor == NULL) ? NFCP_STATUS_NOT_FOUND : NFCP_STATUS_OK;
}

static int nfcp_cls_monitor_list_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_monitor_pkt_index_req_t lreq;
    const nfcp_monitor_t *monitor;
    const char *name;

    if (req_len != NFCP_CLS_MONITOR_PKT_INDEX_REQ_LEN) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_INVALID);
    }
    nfcp_cls_monitor_pkt_index_req_unpack(&lreq, req, req_len);
    monitor = nfcp_monitor_get_by_index(lreq.index);
    if (monitor == NULL) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    name = nfcp_monitor_get_name(monitor);

    return nfcp_cls_monitor_pkt_list_resp_pack(
        dst,
        NFCP_CLS_MONITOR_PAYLOAD_SIZE,
        &(const nfcp_cls_monitor_pkt_list_resp_t) {
            .status = NFCP_STATUS_OK,
            .count = nfcp_monitor_get_count(),
            .channels = nfcp_monitor_get_channels(monitor),
            .buffer = nfcp_monitor_get_buffer_size(monitor),
            .state = (uint8_t) nfcp_monitor_get_state(monitor),
            .name = name,
            /* A name longer than the packet is cut */
            .name_len = nfcp_text_len(name, NFCP_CLS_MONITOR_PAYLOAD_SIZE - NFCP_CLS_MONITOR_PKT_LIST_RESP_LEN),
        });
}

static int nfcp_cls_monitor_open_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_monitor_pkt_open_req_t oreq;
    nfcp_cls_monitor_name_t name;
    nfcp_monitor_t *monitor;
    nfcp_status_t status;
    sc_t *sched;

    if (nfcp_cls_monitor_pkt_open_req_unpack(&oreq, req, req_len) < 0) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_INVALID);
    }
    status = nfcp_cls_monitor_find(nfcp, oreq.index, &monitor);
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_monitor_status(dst, status);
    }
    sched = nfcp_cls_monitor_name(name, oreq.schedule, oreq.schedule_len) ? sc_get(name) : NULL;
    if (sched == NULL) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    status = nfcp_monitor_open(monitor, nfcp, sched, oreq.decimation);
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_monitor_status(dst, status);
    }
    return nfcp_cls_monitor_pkt_open_resp_pack(
        dst,
        NFCP_CLS_MONITOR_PAYLOAD_SIZE,
        &(const nfcp_cls_monitor_pkt_open_resp_t) {
            .status = NFCP_STATUS_OK,
            .period = sc_get_period(sched),
        });
}

static int nfcp_cls_monitor_set_channel_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_monitor_pkt_channel_req_t creq;
    nfcp_cls_monitor_name_t name;
    nfcp_monitor_t *monitor;
    nfcp_status_t status;
    const void *value;
    lk_type_t type = LK_TYPE_NULL;

    if (nfcp_cls_monitor_pkt_channel_req_unpack(&creq, req, req_len) < 0) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_INVALID);
    }
    status = nfcp_cls_monitor_find(nfcp, creq.index, &monitor);
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_monitor_status(dst, status);
    }
    value = nfcp_cls_monitor_name(name, creq.output, creq.output_len) ? lk_find(name, &type) : NULL;
    if (value == NULL) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    status = nfcp_monitor_set_channel(monitor, nfcp, creq.channel, type, value);
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_monitor_status(dst, status);
    }
    return nfcp_cls_monitor_pkt_channel_resp_pack(
        dst,
        NFCP_CLS_MONITOR_PAYLOAD_SIZE,
        &(const nfcp_cls_monitor_pkt_channel_resp_t) {
            .status = NFCP_STATUS_OK,
            .type = (uint8_t) type,
        });
}

static int nfcp_cls_monitor_start_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_monitor_pkt_start_req_t sreq;
    nfcp_monitor_t *monitor;
    nfcp_status_t status;

    if (req_len != NFCP_CLS_MONITOR_PKT_START_REQ_LEN) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_INVALID);
    }
    nfcp_cls_monitor_pkt_start_req_unpack(&sreq, req, req_len);
    status = nfcp_cls_monitor_find(nfcp, sreq.index, &monitor);
    if (status == NFCP_STATUS_OK) {
        status = nfcp_monitor_start(monitor, nfcp, sreq.channels);
    }
    return nfcp_cls_monitor_status(dst, status);
}

static int nfcp_cls_monitor_stop_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_monitor_pkt_index_req_t sreq;
    nfcp_monitor_t *monitor;
    nfcp_status_t status;

    if (req_len != NFCP_CLS_MONITOR_PKT_INDEX_REQ_LEN) {
        return nfcp_cls_monitor_status(dst, NFCP_STATUS_INVALID);
    }
    nfcp_cls_monitor_pkt_index_req_unpack(&sreq, req, req_len);
    status = nfcp_cls_monitor_find(nfcp, sreq.index, &monitor);
    if (status == NFCP_STATUS_OK) {
        status = nfcp_monitor_stop(monitor, nfcp);
    }
    return nfcp_cls_monitor_status(dst, status);
}

/**
 * Sends the response to a request: BUSY while the configuration loads, else from build
 *
 * The response is built before the transmission is taken: build waits for the sender of the monitor, which takes the
 * transmission (nfcp_monitor.h). Not inlined: -O3 would copy it into the handler of every operation.
 */
static __attribute__((noinline)) nfcp_op_status_t nfcp_cls_monitor_reply(
    nfcp_t *nfcp,
    uint8_t op,
    uint8_t seq_nr,
    const uint8_t *req,
    int req_len,
    nfcp_cls_monitor_build_t build)
{
    uint8_t resp[NFCP_CLS_MONITOR_PAYLOAD_SIZE];
    int resp_len;
    int len;

    if (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        resp_len = nfcp_cls_monitor_status(resp, NFCP_STATUS_BUSY);
    } else {
        resp_len = build(nfcp, resp, req, req_len);
    }

    if (0 != nfcp_tx_take(nfcp)) {
        return NFCP_OP_STATUS_ERROR;
    }
    len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_MONITOR, op, true, true, seq_nr);
    memcpy(&nfcp->tx_buffer[len], resp, (size_t) resp_len);
    nfcp_tx_packet(nfcp, nfcp->tx_buffer, len + resp_len);
    nfcp_tx_give(nfcp);
    return NFCP_OP_STATUS_SUCCESS;
}

/* The handler of an operation: the reply of nfcp_cls_monitor_<name>_build() */
#define NFCP_CLS_MONITOR_HANDLER(_name, _op)                                                                 \
    static nfcp_op_status_t nfcp_cls_monitor_op_##_name(                                                     \
        nfcp_t *nfcp, void *cls_storage, bool is_call, uint8_t seq_nr, uint8_t *payload, int length)         \
    {                                                                                                        \
        return nfcp_cls_monitor_reply(nfcp, _op, seq_nr, payload, length, nfcp_cls_monitor_##_name##_build); \
    }

NFCP_CLS_MONITOR_HANDLER(
    list,
    NFCP_CLS_MONITOR_OP_LIST)
NFCP_CLS_MONITOR_HANDLER(
    open,
    NFCP_CLS_MONITOR_OP_OPEN)
NFCP_CLS_MONITOR_HANDLER(
    set_channel,
    NFCP_CLS_MONITOR_OP_SET_CHANNEL)
NFCP_CLS_MONITOR_HANDLER(
    start,
    NFCP_CLS_MONITOR_OP_START)
NFCP_CLS_MONITOR_HANDLER(
    stop,
    NFCP_CLS_MONITOR_OP_STOP)

const static nfcp_operation_t nfcp_cls_monitor_ops[NFCP_CLS_MONITOR_NUM_OPS] = {
    [NFCP_CLS_MONITOR_OP_LIST] = {.handler = nfcp_cls_monitor_op_list, .handle_call = true},
    [NFCP_CLS_MONITOR_OP_OPEN] = {.handler = nfcp_cls_monitor_op_open, .handle_call = true},
    [NFCP_CLS_MONITOR_OP_SET_CHANNEL] = {.handler = nfcp_cls_monitor_op_set_channel, .handle_call = true},
    [NFCP_CLS_MONITOR_OP_START] = {.handler = nfcp_cls_monitor_op_start, .handle_call = true},
    [NFCP_CLS_MONITOR_OP_STOP] = {.handler = nfcp_cls_monitor_op_stop, .handle_call = true},
};

const nfcp_cls_t nfcp_cls_monitor = {
    .cls_id = NFCP_CLS_MONITOR,
    .init = nfcp_cls_monitor_init,
    .reset = nfcp_cls_monitor_reset,
    .num_ops = NFCP_CLS_MONITOR_NUM_OPS,
    .ops = nfcp_cls_monitor_ops,
};
