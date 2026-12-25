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
 * The class PARAM of docs/nfcp-specification.md section 7.6: the `var` parameters of core/param.h. Every operation
 * is a request, answered from the status byte on.
 *
 * While the configuration loads, every request gets BUSY: the loader still adds parameters, and fixes their set
 * (param_fix()) before the load state leaves running.
 */

#include "module/nfcp/nfcp_cls_param.h"
#include "module/nfcp/nfcp.h"
#include "module/nfcp/nfcp_cls_param_pkt.h"

#include "core/identity.h"
#include "core/param.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Room for the payload of a response, after its header */
#define NFCP_CLS_PARAM_PAYLOAD_SIZE (NFCP_MAX_PACKET_LENGTH - NFCP_PKT_HDR_CALL_LEN)

/* LIST sends the whole name: none is cut */
_Static_assert(
    NFCP_CLS_PARAM_PKT_LIST_RESP_LEN + PARAM_NAME_MAX <= NFCP_CLS_PARAM_PAYLOAD_SIZE,
    "LIST response does not fit");
_Static_assert(
    NFCP_CLS_PARAM_PKT_DIGEST_RESP_LEN == 7 + SHA256_SIZE,
    "Digest field differs from SHA-256");

/**
 * Writes the payload of a response from the status byte on
 *
 * @param dst room for NFCP_CLS_PARAM_PAYLOAD_SIZE bytes
 * @return the length of the payload
 */
typedef int (*nfcp_cls_param_build_t)(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len);

static void *nfcp_cls_param_init(
    nfcp_t *nfcp)
{
    return NULL;
}

static void nfcp_cls_param_reset(
    nfcp_t *nfcp,
    void *cls_storage)
{
}

/**
 * Writes a response of the status byte alone
 */
static int nfcp_cls_param_status(
    uint8_t *dst,
    nfcp_status_t status)
{
    return nfcp_cls_param_pkt_status_pack(
        dst,
        NFCP_CLS_PARAM_PAYLOAD_SIZE,
        &(const nfcp_cls_param_pkt_status_t) {
            .status = status,
        });
}

/**
 * Looks up the parameter of a name tail
 *
 * Not inlined: GET and SET share it.
 *
 * @return the parameter, or NULL for a name of no `var` line, such as an empty one
 */
static __attribute__((noinline)) param_t *nfcp_cls_param_find(
    const char *name,
    int name_len)
{
    char buf[PARAM_NAME_MAX + 1];

    /* A 0x00 would end the name early, and match a shorter one */
    if (name_len <= 0 || name_len > PARAM_NAME_MAX || memchr(name, '\0', (size_t) name_len) != NULL) {
        return NULL;
    }
    memcpy(buf, name, (size_t) name_len);
    buf[name_len] = '\0';
    return param_get(buf);
}

/**
 * Writes the response of GET and SET: type and current value
 */
static int nfcp_cls_param_value(
    uint8_t *dst,
    const param_t *param)
{
    lk_type_t type = param_get_type(param);

    return nfcp_cls_param_pkt_value_resp_pack(
        dst,
        NFCP_CLS_PARAM_PAYLOAD_SIZE,
        &(const nfcp_cls_param_pkt_value_resp_t) {
            .status = NFCP_STATUS_OK,
            .type = (uint8_t) type,
            .value = param_value_to_word(type, param_get_value(param)),
        });
}

static int nfcp_cls_param_get_digest_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_param_pkt_digest_resp_t resp = {
        .status = NFCP_STATUS_OK,
        .count = param_get_count(),
        .changes = param_get_change_count(),
    };

    if (req_len != 0) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_INVALID);
    }
    param_get_digest(resp.digest);
    return nfcp_cls_param_pkt_digest_resp_pack(dst, NFCP_CLS_PARAM_PAYLOAD_SIZE, &resp);
}

static int nfcp_cls_param_list_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_param_pkt_list_req_t lreq;
    const param_t *param;
    const char *name;
    param_value_t min;
    param_value_t max;
    lk_type_t type;

    if (req_len != NFCP_CLS_PARAM_PKT_LIST_REQ_LEN) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_INVALID);
    }
    nfcp_cls_param_pkt_list_req_unpack(&lreq, req, req_len);
    param = param_get_by_index(lreq.index);
    if (param == NULL) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    name = param_get_name(lreq.index);
    type = param_get_type(param);
    param_get_range(param, &min, &max);

    return nfcp_cls_param_pkt_list_resp_pack(
        dst,
        NFCP_CLS_PARAM_PAYLOAD_SIZE,
        &(const nfcp_cls_param_pkt_list_resp_t) {
            .status = NFCP_STATUS_OK,
            .type = (uint8_t) type,
            .value = param_value_to_word(type, param_get_value(param)),
            .min = param_value_to_word(type, min),
            .max = param_value_to_word(type, max),
            .name = name,
            .name_len = (uint16_t) strlen(name),
        });
}

static int nfcp_cls_param_get_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    /* The request is the name */
    const param_t *param = nfcp_cls_param_find((const char *) req, req_len);

    if (param == NULL) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    return nfcp_cls_param_value(dst, param);
}

static int nfcp_cls_param_set_build(
    nfcp_t *nfcp,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_param_pkt_set_req_t sreq;
    param_t *param;
    param_value_t value;

    if (nfcp_cls_param_pkt_set_req_unpack(&sreq, req, req_len) < 0) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_INVALID);
    }
    if (nfcp_write_prohibited(nfcp)) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_BLOCKED);
    }
    param = nfcp_cls_param_find(sreq.name, sreq.name_len);
    if (param == NULL) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    if (sreq.type != param_get_type(param)) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_TYPE);
    }

    if (sreq.type == LK_TYPE_BOOL) {
        if (sreq.value > 1) {
            return nfcp_cls_param_status(dst, NFCP_STATUS_INVALID);
        }
        value.b = sreq.value != 0;
    } else {
        /* A float and an int32_t share the 32 bits of the union, in the byte order of the CPU */
        memcpy(&value, &sreq.value, sizeof(sreq.value));
    }
    /* Fails only outside the range, a float NaN included, as the type matches */
    if (param_set_value(param, sreq.type, value) < 0) {
        return nfcp_cls_param_status(dst, NFCP_STATUS_RANGE);
    }
    return nfcp_cls_param_value(dst, param);
}

/**
 * Sends the response to a request: BUSY while the configuration loads, else from build
 *
 * The response is built before the transmission is taken, as the digest takes a SHA-256 over all parameters. Not
 * inlined: -O3 would copy it into the handler of every operation.
 */
static __attribute__((noinline)) nfcp_op_status_t nfcp_cls_param_reply(
    nfcp_t *nfcp,
    uint8_t op,
    uint8_t seq_nr,
    const uint8_t *req,
    int req_len,
    nfcp_cls_param_build_t build)
{
    uint8_t resp[NFCP_CLS_PARAM_PAYLOAD_SIZE];
    int resp_len;
    int len;

    if (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        resp_len = nfcp_cls_param_status(resp, NFCP_STATUS_BUSY);
    } else {
        resp_len = build(nfcp, resp, req, req_len);
    }

    if (0 != nfcp_tx_take(nfcp)) {
        return NFCP_OP_STATUS_ERROR;
    }
    len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_PARAM, op, true, true, seq_nr);
    memcpy(&nfcp->tx_buffer[len], resp, (size_t) resp_len);
    nfcp_tx_packet(nfcp, nfcp->tx_buffer, len + resp_len);
    nfcp_tx_give(nfcp);
    return NFCP_OP_STATUS_SUCCESS;
}

/* The handler of an operation: the reply of nfcp_cls_param_<name>_build() */
#define NFCP_CLS_PARAM_HANDLER(_name, _op) \
    static nfcp_op_status_t nfcp_cls_param_op_ ## _name( \
        nfcp_t *nfcp, \
        void *cls_storage, \
        bool is_call, \
        uint8_t seq_nr, \
        uint8_t *payload, \
        int length) \
    { \
        return nfcp_cls_param_reply(nfcp, _op, seq_nr, payload, length, nfcp_cls_param_ ## _name ## _build); \
    }

NFCP_CLS_PARAM_HANDLER(get_digest, NFCP_CLS_PARAM_OP_GET_DIGEST)
NFCP_CLS_PARAM_HANDLER(list, NFCP_CLS_PARAM_OP_LIST)
NFCP_CLS_PARAM_HANDLER(get, NFCP_CLS_PARAM_OP_GET)
NFCP_CLS_PARAM_HANDLER(set, NFCP_CLS_PARAM_OP_SET)

const static nfcp_operation_t nfcp_cls_param_ops[NFCP_CLS_PARAM_NUM_OPS] = {
    [NFCP_CLS_PARAM_OP_GET_DIGEST] = {.handler = nfcp_cls_param_op_get_digest, .handle_call = true},
    [NFCP_CLS_PARAM_OP_LIST] = {.handler = nfcp_cls_param_op_list, .handle_call = true},
    [NFCP_CLS_PARAM_OP_GET] = {.handler = nfcp_cls_param_op_get, .handle_call = true},
    [NFCP_CLS_PARAM_OP_SET] = {.handler = nfcp_cls_param_op_set, .handle_call = true},
};

const nfcp_cls_t nfcp_cls_param = {
    .cls_id = NFCP_CLS_PARAM,
    .init = nfcp_cls_param_init,
    .reset = nfcp_cls_param_reset,
    .num_ops = NFCP_CLS_PARAM_NUM_OPS,
    .ops = nfcp_cls_param_ops,
};
