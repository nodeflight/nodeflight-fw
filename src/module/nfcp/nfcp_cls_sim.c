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
 * The class SIM of docs/nfcp-specification.md section 7.7: runs the simulation of module/sim/sim.h step by step from
 * the host. Every operation is a request, answered from the status byte on. Built for the native target only.
 *
 * A run belongs to the session that started it: the end of the session stops it.
 */

#include "module/nfcp/nfcp_cls_sim.h"
#include "module/nfcp/nfcp.h"
#include "module/nfcp/nfcp_cls_mgmt.h"
#include "module/nfcp/nfcp_cls_sim_pkt.h"

#include "core/identity.h"
#include "core/nfrec.h"
#include "integration/rtos.h"
#include "module/sim/sim.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Room for the payload of a response, after its header */
#define NFCP_CLS_SIM_PAYLOAD_SIZE (NFCP_MAX_PACKET_LENGTH - NFCP_PKT_HDR_CALL_LEN)

typedef enum {
    NFCP_CLS_SIM_IDLE,
    /* The host waits for REACHED */
    NFCP_CLS_SIM_WAITING,
} nfcp_cls_sim_tag_t;

/* Guarded by the transmission (nfcp_tx_take()), as the driver of the simulation sends REACHED */
typedef struct {
    nfcp_t *nfcp;
    nfcp_cls_sim_tag_t tag;
    union {
        /* NFCP_CLS_SIM_WAITING */
        struct {
            uint64_t until_us;
        } waiting;
    } u;
} nfcp_cls_sim_t;

/**
 * Executes a request and writes the payload of its response from the status byte on
 *
 * @param dst room for NFCP_CLS_SIM_PAYLOAD_SIZE bytes
 * @return the length of the payload
 */
typedef int (*nfcp_cls_sim_build_t)(
    nfcp_cls_sim_t *cls,
    uint8_t *dst,
    const uint8_t *req,
    int req_len);

static void *nfcp_cls_sim_init(
    nfcp_t *nfcp)
{
    nfcp_cls_sim_t *cls = rtos_malloc(sizeof(nfcp_cls_sim_t));

    cls->nfcp = nfcp;
    cls->tag = NFCP_CLS_SIM_IDLE;
    return cls;
}

static void nfcp_cls_sim_reset(
    nfcp_t *nfcp,
    void *cls_storage)
{
    nfcp_cls_sim_t *cls = cls_storage;

    sim_stop(cls);
    if (0 == nfcp_tx_take(nfcp)) {
        cls->tag = NFCP_CLS_SIM_IDLE;
        nfcp_tx_give(nfcp);
    }
}

/**
 * Sends REACHED at the end of a run; called by the driver of the simulation
 */
static void nfcp_cls_sim_reached(
    uint64_t time_us,
    void *storage)
{
    nfcp_cls_sim_t *cls = storage;
    nfcp_t *nfcp = cls->nfcp;
    int len;

    if (0 != nfcp_tx_take(nfcp)) {
        return;
    }
    /* A session that ended after the run does not get the message, nor does the one after it */
    if (cls->tag == NFCP_CLS_SIM_WAITING && cls->u.waiting.until_us == time_us) {
        cls->tag = NFCP_CLS_SIM_IDLE;
        len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_REACHED, false, false, 0);
        len += nfcp_cls_sim_pkt_time_pack(
            &nfcp->tx_buffer[len],
            NFCP_CLS_SIM_PAYLOAD_SIZE,
            &(const nfcp_cls_sim_pkt_time_t) {
                .time = time_us,
            });
        nfcp_tx_packet(nfcp, nfcp->tx_buffer, len);
    }
    nfcp_tx_give(nfcp);
}

/**
 * Writes a response of the status byte alone
 */
static int nfcp_cls_sim_status(
    uint8_t *dst,
    nfcp_status_t status)
{
    return nfcp_cls_sim_pkt_status_pack(
        dst,
        NFCP_CLS_SIM_PAYLOAD_SIZE,
        &(const nfcp_cls_sim_pkt_status_t) {
            .status = status,
        });
}

/**
 * Writes the response of the status byte for a result of the simulation
 */
static int nfcp_cls_sim_result(
    uint8_t *dst,
    sim_status_t result)
{
    static const nfcp_status_t status[] = {
        [SIM_STATUS_OK] = NFCP_STATUS_OK,
        [SIM_STATUS_BUSY] = NFCP_STATUS_BUSY,
        [SIM_STATUS_RANGE] = NFCP_STATUS_RANGE,
        [SIM_STATUS_TYPE] = NFCP_STATUS_TYPE,
    };

    return nfcp_cls_sim_status(dst, status[result]);
}

static int nfcp_cls_sim_get_state_build(
    nfcp_cls_sim_t *cls,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    if (req_len != 0) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_INVALID);
    }
    if (!sim_exists()) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    return nfcp_cls_sim_pkt_state_resp_pack(
        dst,
        NFCP_CLS_SIM_PAYLOAD_SIZE,
        &(const nfcp_cls_sim_pkt_state_resp_t) {
            .status = NFCP_STATUS_OK,
            .time = sim_get_time_us(),
            .running = sim_is_running(),
        });
}

static int nfcp_cls_sim_run_until_build(
    nfcp_cls_sim_t *cls,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_sim_pkt_time_t treq;
    sim_status_t result;

    if (req_len != NFCP_CLS_SIM_PKT_TIME_LEN) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_INVALID);
    }
    nfcp_cls_sim_pkt_time_unpack(&treq, req, req_len);
    if (!nfcp_cls_mgmt_has_session(cls->nfcp)) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_NO_SESSION);
    }
    if (!sim_exists()) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    result = sim_run_until(treq.time, nfcp_cls_sim_reached, cls);
    if (result == SIM_STATUS_OK) {
        cls->tag = NFCP_CLS_SIM_WAITING;
        cls->u.waiting.until_us = treq.time;
    }
    return nfcp_cls_sim_result(dst, result);
}

/**
 * Returns the input of a name in a request, or NULL for an unknown one
 */
static sim_in_t *nfcp_cls_sim_get_input(
    const char *req_name,
    int len)
{
    nfrec_name_t name;

    /* A 0x00 would end the name early, and match a shorter one */
    if (len > NFREC_NAME_MAX || memchr(req_name, '\0', len) != NULL) {
        return NULL;
    }
    memcpy(name, req_name, len);
    name[len] = '\0';
    return sim_in_get_by_name(name);
}

static int nfcp_cls_sim_set_input_build(
    nfcp_cls_sim_t *cls,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_sim_pkt_input_req_t ireq;
    sim_in_t *in;

    if (nfcp_cls_sim_pkt_input_req_unpack(&ireq, req, req_len) < 0) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_INVALID);
    }
    in = nfcp_cls_sim_get_input(ireq.name, ireq.name_len);
    if (in == NULL) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    return nfcp_cls_sim_result(dst, sim_set_input_float(in, ireq.value));
}

static int nfcp_cls_sim_set_input_bool_build(
    nfcp_cls_sim_t *cls,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_sim_pkt_input_bool_req_t ireq;
    sim_in_t *in;

    if (nfcp_cls_sim_pkt_input_bool_req_unpack(&ireq, req, req_len) < 0 || ireq.value > 1) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_INVALID);
    }
    in = nfcp_cls_sim_get_input(ireq.name, ireq.name_len);
    if (in == NULL) {
        return nfcp_cls_sim_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    return nfcp_cls_sim_result(dst, sim_set_input_bool(in, ireq.value != 0));
}

/**
 * Sends the response to a request: BUSY while the configuration loads, else from build
 *
 * The transmission is taken before the request executes, so the response to RUN_UNTIL precedes the packets of the run.
 */
static nfcp_op_status_t nfcp_cls_sim_reply(
    nfcp_t *nfcp,
    void *cls_storage,
    uint8_t op,
    uint8_t seq_nr,
    const uint8_t *req,
    int req_len,
    nfcp_cls_sim_build_t build)
{
    uint8_t *dst;
    int len;

    if (0 != nfcp_tx_take(nfcp)) {
        return NFCP_OP_STATUS_ERROR;
    }
    len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_SIM, op, true, true, seq_nr);
    dst = &nfcp->tx_buffer[len];
    if (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        len += nfcp_cls_sim_status(dst, NFCP_STATUS_BUSY);
    } else {
        len += build(cls_storage, dst, req, req_len);
    }
    nfcp_tx_packet(nfcp, nfcp->tx_buffer, len);
    nfcp_tx_give(nfcp);
    return NFCP_OP_STATUS_SUCCESS;
}

/* The handler of an operation: the reply of nfcp_cls_sim_<name>_build() */
#define NFCP_CLS_SIM_HANDLER(_name, _op)                                                                          \
    static nfcp_op_status_t nfcp_cls_sim_op_##_name(                                                              \
        nfcp_t *nfcp, void *cls_storage, bool is_call, uint8_t seq_nr, uint8_t *payload, int length)              \
    {                                                                                                             \
        return nfcp_cls_sim_reply(nfcp, cls_storage, _op, seq_nr, payload, length, nfcp_cls_sim_##_name##_build); \
    }

NFCP_CLS_SIM_HANDLER(
    get_state,
    NFCP_CLS_SIM_OP_GET_STATE)
NFCP_CLS_SIM_HANDLER(
    run_until,
    NFCP_CLS_SIM_OP_RUN_UNTIL)
NFCP_CLS_SIM_HANDLER(
    set_input,
    NFCP_CLS_SIM_OP_SET_INPUT)
NFCP_CLS_SIM_HANDLER(
    set_input_bool,
    NFCP_CLS_SIM_OP_SET_INPUT_BOOL)

const static nfcp_operation_t nfcp_cls_sim_ops[NFCP_CLS_SIM_NUM_OPS] = {
    [NFCP_CLS_SIM_OP_GET_STATE] = {.handler = nfcp_cls_sim_op_get_state, .handle_call = true},
    [NFCP_CLS_SIM_OP_RUN_UNTIL] = {.handler = nfcp_cls_sim_op_run_until, .handle_call = true},
    [NFCP_CLS_SIM_OP_SET_INPUT] = {.handler = nfcp_cls_sim_op_set_input, .handle_call = true},
    [NFCP_CLS_SIM_OP_SET_INPUT_BOOL] = {.handler = nfcp_cls_sim_op_set_input_bool, .handle_call = true},
};

const nfcp_cls_t nfcp_cls_sim = {
    .cls_id = NFCP_CLS_SIM,
    .init = nfcp_cls_sim_init,
    .reset = nfcp_cls_sim_reset,
    .num_ops = NFCP_CLS_SIM_NUM_OPS,
    .ops = nfcp_cls_sim_ops,
};
