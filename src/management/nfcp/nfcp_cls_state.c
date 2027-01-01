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
 * The class STATE of docs/nfcp-specification.md section 7.5: what the device runs and how it runs. Every operation
 * is a request with a fixed request length, answered from the status byte on.
 */

#include "management/nfcp/nfcp_cls_state.h"
#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_cls_state_pkt.h"
#include "management/nfcp/nfcp_identity.h"

#include "core/identity.h"
#include "core/scheduler.h"
#include "integration/heap.h"
#include "integration/rtos.h"
#include "core/platform.h"

#include <stddef.h>
#include <string.h>

/* Room for the payload of a response, after its header */
#define NFCP_CLS_STATE_PAYLOAD_SIZE (NFCP_MAX_PACKET_LENGTH - NFCP_PKT_HDR_CALL_LEN)

/* The fixed responses fit; the tails are cut to fit by their builders */
_Static_assert(
    NFCP_CLS_STATE_PKT_STATUS_LEN + NFCP_IDENTITY_LEN <= NFCP_CLS_STATE_PAYLOAD_SIZE,
    "GET_IDENTITY response does not fit");
_Static_assert(
    NFCP_CLS_STATE_PKT_LOAD_RESP_LEN + IDENTITY_REASON_SIZE <= NFCP_CLS_STATE_PAYLOAD_SIZE,
    "GET_LOAD reason does not fit");
_Static_assert(
    NFCP_CLS_STATE_PKT_CHIP_ID_RESP_LEN + PLATFORM_CHIP_ID_MAX <= NFCP_CLS_STATE_PAYLOAD_SIZE,
    "GET_CHIP_ID response does not fit");

/**
 * Writes the payload of a response from the status byte on, for a request of the length of its operation
 *
 * @param dst room for NFCP_CLS_STATE_PAYLOAD_SIZE bytes
 * @return the length of the payload
 */
typedef int (*nfcp_cls_state_build_t)(
    uint8_t *dst,
    const uint8_t *req);

static int nfcp_cls_state_init(
    nfcp_t *nfcp,
    void *cls_storage);

static void nfcp_cls_state_reset(
    nfcp_t *nfcp,
    void *cls_storage);

static nfcp_op_status_t nfcp_cls_state_op_get_identity(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_state_op_get_load(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_state_op_get_health(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_state_op_get_schedule(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_state_op_get_chip_id(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

const static nfcp_operation_t nfcp_cls_state_ops[NFCP_CLS_STATE_NUM_OPS] = {
    [NFCP_CLS_STATE_OP_GET_IDENTITY] =
        {
            .handler = nfcp_cls_state_op_get_identity,
            .handle_call = true,
        },
    [NFCP_CLS_STATE_OP_GET_LOAD] =
        {
            .handler = nfcp_cls_state_op_get_load,
            .handle_call = true,
        },
    [NFCP_CLS_STATE_OP_GET_HEALTH] =
        {
            .handler = nfcp_cls_state_op_get_health,
            .handle_call = true,
        },
    [NFCP_CLS_STATE_OP_GET_SCHEDULE] =
        {
            .handler = nfcp_cls_state_op_get_schedule,
            .handle_call = true,
        },
    [NFCP_CLS_STATE_OP_GET_CHIP_ID] =
        {
            .handler = nfcp_cls_state_op_get_chip_id,
            .handle_call = true,
        },
};

const nfcp_cls_t nfcp_cls_state = {
    .cls_id = NFCP_CLS_STATE,
    .init = nfcp_cls_state_init,
    .reset = nfcp_cls_state_reset,
    .num_ops = NFCP_CLS_STATE_NUM_OPS,
    .ops = nfcp_cls_state_ops,
};

static int nfcp_cls_state_init(
    nfcp_t *nfcp,
    void *cls_storage)
{
    return 0;
}

static void nfcp_cls_state_reset(
    nfcp_t *nfcp,
    void *cls_storage)
{
}

/**
 * Writes a response of the status byte alone
 */
static int nfcp_cls_state_status(
    uint8_t *dst,
    nfcp_status_t status)
{
    return nfcp_cls_state_pkt_status_pack(
        dst,
        NFCP_CLS_STATE_PAYLOAD_SIZE,
        &(const nfcp_cls_state_pkt_status_t) {
            .status = status,
        });
}

/**
 * Sends the response to a request: INVALID for a request of another length than req_size, else from build
 *
 * Not inlined: -O3 would copy it into the handler of every operation.
 */
static __attribute__((noinline)) nfcp_op_status_t nfcp_cls_state_reply(
    nfcp_t *nfcp,
    uint8_t op,
    uint8_t seq_nr,
    const uint8_t *req,
    int req_len,
    int req_size,
    nfcp_cls_state_build_t build)
{
    int len;

    if (0 != nfcp_tx_take(nfcp)) {
        return NFCP_OP_STATUS_ERROR;
    }
    len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_STATE, op, true, true, seq_nr);
    if (req_len != req_size) {
        len += nfcp_cls_state_status(&nfcp->tx_buffer[len], NFCP_STATUS_INVALID);
    } else {
        len += build(&nfcp->tx_buffer[len], req);
    }
    nfcp_tx_packet(nfcp, nfcp->tx_buffer, len);
    nfcp_tx_give(nfcp);
    return NFCP_OP_STATUS_SUCCESS;
}

static int nfcp_cls_state_identity(
    uint8_t *dst,
    const uint8_t *req)
{
    int len = nfcp_cls_state_status(dst, NFCP_STATUS_OK);
    return len + nfcp_identity_pack(&dst[len]);
}

static int nfcp_cls_state_load(
    uint8_t *dst,
    const uint8_t *req)
{
    /* Written in place: the pack moves the text onto itself */
    char *text = (char *) &dst[NFCP_CLS_STATE_PKT_LOAD_RESP_LEN];
    /* Read once: a stop seen after this read belongs to a later state than the one reported */
    identity_load_state_t state = identity_get_load_state();
    const char *reason = (state == IDENTITY_LOAD_RUNNING) ? NULL : identity_get_load_reason();
    const char *path;
    uint32_t line = 0;
    uint16_t reason_len;
    uint16_t path_len = 0;
    uint16_t text_len = 0;

    if (reason != NULL) {
        path = identity_get_load_path(&line);
        reason_len = nfcp_text_len(reason, IDENTITY_REASON_SIZE - 1);
        if (path != NULL) {
            /* The path gives way to the reason: its end is cut */
            path_len = nfcp_text_len(
                path, NFCP_CLS_STATE_PAYLOAD_SIZE - NFCP_CLS_STATE_PKT_LOAD_RESP_LEN - 1 - reason_len);
            memcpy(text, path, path_len);
        }
        text[path_len] = '\0';
        memcpy(&text[path_len + 1], reason, reason_len);
        text_len = path_len + 1 + reason_len;
    }

    return nfcp_cls_state_pkt_load_resp_pack(
        dst,
        NFCP_CLS_STATE_PAYLOAD_SIZE,
        &(const nfcp_cls_state_pkt_load_resp_t) {
            .status = NFCP_STATUS_OK,
            .state = (uint8_t) state,
            /* Read after the state: the number is final once the load has ended */
            .stages = identity_get_stages_started(),
            .line = line,
            .text = text,
            .text_len = text_len,
        });
}

static int nfcp_cls_state_health(
    uint8_t *dst,
    const uint8_t *req)
{
    return nfcp_cls_state_pkt_health_resp_pack(
        dst,
        NFCP_CLS_STATE_PAYLOAD_SIZE,
        &(const nfcp_cls_state_pkt_health_resp_t) {
            .status = NFCP_STATUS_OK,
            .uptime_ms = rtos_ticks_to_ms(rtos_tick_count()),
            .heap_size = heap_get_size(),
            .heap_used = heap_get_usage(),
            .reset_cause = (uint8_t) platform_get_reset_cause(),
        });
}

static int nfcp_cls_state_schedule(
    uint8_t *dst,
    const uint8_t *req)
{
    nfcp_cls_state_pkt_schedule_req_t sreq;
    sc_timing_t timing;
    const sc_t *sched;
    const char *name;

    nfcp_cls_state_pkt_schedule_req_unpack(&sreq, req, NFCP_CLS_STATE_PKT_SCHEDULE_REQ_LEN);
    sched = sc_get_by_index(sreq.index);
    if (sched == NULL) {
        return nfcp_cls_state_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    sc_get_timing(sched, &timing);
    name = sc_get_name(sched);

    return nfcp_cls_state_pkt_schedule_resp_pack(
        dst,
        NFCP_CLS_STATE_PAYLOAD_SIZE,
        &(const nfcp_cls_state_pkt_schedule_resp_t) {
            .status = NFCP_STATUS_OK,
            .count = sc_get_count(),
            .runs = timing.runs,
            .period_last_us = timing.period_last_us,
            .period_max_us = timing.period_max_us,
            .exec_last_us = timing.exec_last_us,
            .exec_max_us = timing.exec_max_us,
            .name = name,
            /* A name longer than the packet is cut */
            .name_len = nfcp_text_len(name, NFCP_CLS_STATE_PAYLOAD_SIZE - NFCP_CLS_STATE_PKT_SCHEDULE_RESP_LEN),
        });
}

static int nfcp_cls_state_chip_id(
    uint8_t *dst,
    const uint8_t *req)
{
    const uint8_t *id;
    uint8_t id_len = platform_get_chip_id(&id);

    return nfcp_cls_state_pkt_chip_id_resp_pack(
        dst,
        NFCP_CLS_STATE_PAYLOAD_SIZE,
        &(const nfcp_cls_state_pkt_chip_id_resp_t) {
            .status = NFCP_STATUS_OK,
            .id = id,
            .id_len = id_len,
        });
}

static nfcp_op_status_t nfcp_cls_state_op_get_identity(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    return nfcp_cls_state_reply(
        nfcp, NFCP_CLS_STATE_OP_GET_IDENTITY, seq_nr, payload, length, 0, nfcp_cls_state_identity);
}

static nfcp_op_status_t nfcp_cls_state_op_get_load(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    return nfcp_cls_state_reply(nfcp, NFCP_CLS_STATE_OP_GET_LOAD, seq_nr, payload, length, 0, nfcp_cls_state_load);
}

static nfcp_op_status_t nfcp_cls_state_op_get_health(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    return nfcp_cls_state_reply(nfcp, NFCP_CLS_STATE_OP_GET_HEALTH, seq_nr, payload, length, 0, nfcp_cls_state_health);
}

static nfcp_op_status_t nfcp_cls_state_op_get_schedule(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    return nfcp_cls_state_reply(
        nfcp,
        NFCP_CLS_STATE_OP_GET_SCHEDULE,
        seq_nr,
        payload,
        length,
        NFCP_CLS_STATE_PKT_SCHEDULE_REQ_LEN,
        nfcp_cls_state_schedule);
}

static nfcp_op_status_t nfcp_cls_state_op_get_chip_id(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    return nfcp_cls_state_reply(
        nfcp, NFCP_CLS_STATE_OP_GET_CHIP_ID, seq_nr, payload, length, 0, nfcp_cls_state_chip_id);
}
