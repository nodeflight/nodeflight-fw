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

#include "module/nfcp/nfcp_cls_mgmt.h"
#include "module/nfcp/nfcp.h"
#include "module/nfcp/nfcp_cls_mgmt_pkt.h"
#include "module/nfcp/nfcp_identity.h"

#include "core/log.h"

#include "integration/rtos.h"
#include "platform/platform.h"

#define NFCP_SESSION_ID_NONE 0x00000000

/* Longest wait for the response of RESET or BOOTLOADER to leave the transmitter */
#define NFCP_CLS_MGMT_RESET_DRAIN_MS 100

#define NFCP_CLS_MGMT_DEBUG 0

#if NFCP_CLS_MGMT_DEBUG
#pragma message "NFCP_CLS_MGMT_DEBUG defined"
#define D_PRINTLN(...) log_println(__VA_ARGS__);
#else
#define D_PRINTLN(...) \
    do {               \
    } while (0)
#endif

typedef struct nfcp_cls_mgmt_s nfcp_cls_mgmt_t;

struct nfcp_cls_mgmt_s {
    uint32_t session_id;
};

static void *nfcp_cls_mgmt_init(nfcp_t *nfcp);

static void nfcp_cls_mgmt_reset(
    nfcp_t *nfcp,
    void *cls_storage);

static nfcp_op_status_t nfcp_cls_op_session_id(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_op_log_message(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_op_invalid_class(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_op_invalid_operation(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_op_reset(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_op_bootloader(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static void nfcp_cls_mgmt_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage);

const static nfcp_operation_t nfcp_cls_mgmt_ops[NFCP_CLS_MGMT_NUM_OPS] = {
    [NFCP_CLS_MGMT_OP_SESSION_ID] =
        {
            .handler = nfcp_cls_op_session_id,
            .handle_call = true,
        },
    [NFCP_CLS_MGMT_OP_LOG_MESSAGE] =
        {
            .handler = nfcp_cls_op_log_message,
            .handle_info = true,
        },
    [NFCP_CLS_MGMT_OP_INVALID_CLASS] =
        {
            .handler = nfcp_cls_op_invalid_class,
            .handle_info = true,
        },
    [NFCP_CLS_MGMT_OP_INVALID_OPERATION] =
        {
            .handler = nfcp_cls_op_invalid_operation,
            .handle_info = true,
        },
    [NFCP_CLS_MGMT_OP_RESET] =
        {
            .handler = nfcp_cls_op_reset,
            .handle_call = true,
        },
    [NFCP_CLS_MGMT_OP_BOOTLOADER] =
        {
            .handler = nfcp_cls_op_bootloader,
            .handle_call = true,
        },
};

const nfcp_cls_t nfcp_cls_mgmt = {
    .cls_id = NFCP_CLS_MGMT,
    .init = nfcp_cls_mgmt_init,
    .reset = nfcp_cls_mgmt_reset,
    .num_ops = NFCP_CLS_MGMT_NUM_OPS,
    .ops = nfcp_cls_mgmt_ops,
};

void *nfcp_cls_mgmt_init(
    nfcp_t *nfcp)
{
    nfcp_cls_mgmt_t *mgmt = rtos_malloc(sizeof(nfcp_cls_mgmt_t));

    /* Before the log task calls the handler, which reads both */
    mgmt->session_id = NFCP_SESSION_ID_NONE;
    nfcp->class_storage[NFCP_CLS_MGMT] = mgmt;
    log_register(nfcp_cls_mgmt_log_handler, nfcp);
    return mgmt;
}

void nfcp_cls_mgmt_reset(
    nfcp_t *nfcp,
    void *cls_storage)
{
    nfcp_cls_mgmt_t *mgmt = cls_storage;
    mgmt->session_id = NFCP_SESSION_ID_NONE;
    D_PRINTLN("mgmt: reset session");
}

/**
 * Writes the session information: version, maximum packet and the identity block
 *
 * @return the length, NFCP_CLS_MGMT_PKT_SESSION_INFO_LEN + NFCP_IDENTITY_LEN
 */
static int nfcp_cls_mgmt_session_info(
    uint8_t *dst,
    int dstlen)
{
    int len = nfcp_cls_mgmt_pkt_session_info_pack(
        dst,
        dstlen,
        &(const nfcp_cls_mgmt_pkt_session_info_t) {
            .version = NFCP_VERSION,
            .max_packet = NFCP_MAX_PACKET_LENGTH,
        });
    return len + nfcp_identity_pack(&dst[len]);
}

nfcp_op_status_t nfcp_cls_op_session_id(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    nfcp_cls_mgmt_t *mgmt = cls_storage;
    bool is_new;
    nfcp_cls_mgmt_pkt_session_id_req_t req;
    if (length != NFCP_CLS_MGMT_PKT_SESSION_ID_REQ_LEN || !is_call ||
        nfcp_cls_mgmt_pkt_session_id_req_unpack(&req, payload, length) < 0) {
        return NFCP_OP_STATUS_ERROR;
    }

    /*
     * Another ID, 0 included, ends the session. The reset sends the abort sequence before the reply, also when no
     * session was open, so a host that opened the port on stale bytes gets the reply intact.
     */
    is_new = mgmt->session_id != req.session_id;
    if (is_new) {
        nfcp_reset(nfcp);
        mgmt->session_id = req.session_id;
        D_PRINTLN("mgmt: new session");
    }

    if (0 == nfcp_tx_take(nfcp)) {
        int resp_len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_SESSION_ID, true, true, seq_nr);
        /* A refresh and an end get an empty reply */
        if (is_new && req.session_id != NFCP_SESSION_ID_NONE) {
            resp_len += nfcp_cls_mgmt_session_info(&nfcp->tx_buffer[resp_len], NFCP_PACKET_BUFFER_SIZE - resp_len);
        }
        nfcp_tx_packet(nfcp, nfcp->tx_buffer, resp_len);
        nfcp_tx_give(nfcp);
    }

    nfcp_refresh_session(nfcp);
    return NFCP_OP_STATUS_SUCCESS;
}

nfcp_op_status_t nfcp_cls_op_log_message(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    /*
     * Nothing that can be done from FW point of view. Accept to not send a status back. Normal logging would be to write a log message to the client, which can lead to an infinite loop
     */
    return NFCP_OP_STATUS_SUCCESS;
}

nfcp_op_status_t nfcp_cls_op_invalid_class(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    /* Nothing that can be done from FW point of view. Accept to not send a status back */
    return NFCP_OP_STATUS_SUCCESS;
}

nfcp_op_status_t nfcp_cls_op_invalid_operation(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    /* Nothing that can be done from FW point of view. Accept to not send a status back */
    return NFCP_OP_STATUS_SUCCESS;
}

/**
 * Answers RESET or BOOTLOADER. With the result NFCP_CLS_MGMT_RESET_RESTART, it also ends the session and waits until the
 * response has left the transmitter, so the caller can restart the device.
 */
static void nfcp_cls_mgmt_reset_reply(
    nfcp_t *nfcp,
    uint8_t op,
    uint8_t seq_nr,
    uint8_t result)
{
    if (0 == nfcp_tx_take(nfcp)) {
        int len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_MGMT, op, true, true, seq_nr);
        len += nfcp_cls_mgmt_pkt_reset_resp_pack(
            &nfcp->tx_buffer[len],
            NFCP_PACKET_BUFFER_SIZE - len,
            &(const nfcp_cls_mgmt_pkt_reset_resp_t) {
                .result = result,
            });
        nfcp_tx_packet(nfcp, nfcp->tx_buffer, len);
        nfcp_tx_give(nfcp);
    }

    if (result == NFCP_CLS_MGMT_RESET_RESTART) {
        /* The end of the session closes the open file, which writes its data to the volume, and sends the abort */
        nfcp_reset(nfcp);
        nfcp->if_ser->tx_wait_done(nfcp->if_ser, rtos_ms_to_ticks(NFCP_CLS_MGMT_RESET_DRAIN_MS));
    }
}

nfcp_op_status_t nfcp_cls_op_reset(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    /* A payload is ignored, so that a later version can add fields */
    uint8_t result = NFCP_CLS_MGMT_RESET_RESTART;

    if (!nfcp_cls_mgmt_has_session(nfcp)) {
        result = NFCP_CLS_MGMT_RESET_NO_SESSION;
    } else if (nfcp_write_prohibited(nfcp)) {
        result = NFCP_CLS_MGMT_RESET_BLOCKED;
    }

    nfcp_cls_mgmt_reset_reply(nfcp, NFCP_CLS_MGMT_OP_RESET, seq_nr, result);
    if (result == NFCP_CLS_MGMT_RESET_RESTART) {
        platform_reset();
    }
    return NFCP_OP_STATUS_SUCCESS;
}

nfcp_op_status_t nfcp_cls_op_bootloader(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    /* A payload is ignored, so that a later version can add fields */
    uint8_t result = NFCP_CLS_MGMT_RESET_RESTART;

    /* Unsupported before blocked: a host that gets blocked knows that the request works once the input is false */
    if (!nfcp_cls_mgmt_has_session(nfcp)) {
        result = NFCP_CLS_MGMT_RESET_NO_SESSION;
    } else if (!platform_has_bootloader()) {
        result = NFCP_CLS_MGMT_RESET_UNSUPPORTED;
    } else if (nfcp_write_prohibited(nfcp)) {
        result = NFCP_CLS_MGMT_RESET_BLOCKED;
    }

    nfcp_cls_mgmt_reset_reply(nfcp, NFCP_CLS_MGMT_OP_BOOTLOADER, seq_nr, result);
    if (result == NFCP_CLS_MGMT_RESET_RESTART) {
        platform_reset_bootloader();
    }
    return NFCP_OP_STATUS_SUCCESS;
}

bool nfcp_cls_mgmt_has_session(
    nfcp_t *nfcp)
{
    const nfcp_cls_mgmt_t *mgmt = nfcp->class_storage[NFCP_CLS_MGMT];

    return mgmt->session_id != NFCP_SESSION_ID_NONE;
}

void nfcp_cls_mgmt_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    nfcp_t *nfcp = storage;
    nfcp_cls_mgmt_t *mgmt = nfcp->class_storage[NFCP_CLS_MGMT];
    uint8_t *text;
    uint16_t text_max;
    uint16_t task_len;
    uint16_t msg_len;

    if (mgmt->session_id != NFCP_SESSION_ID_NONE) {
        if (0 == nfcp_tx_take(nfcp)) {
            int len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_LOG_MESSAGE, false, false, 0);
            /* The text is composed where the tail goes, as pack() allows; it ends at the maximum packet length */
            text = &nfcp->tx_buffer[len + NFCP_CLS_MGMT_PKT_LOG_MESSAGE_LEN];
            text_max = NFCP_MAX_PACKET_LENGTH - len - NFCP_CLS_MGMT_PKT_LOG_MESSAGE_LEN;

            /* TODO: Better packing */
            /* TODO: Include Tick */

            /* message - task name, then the field delimiter and the message */
            task_len = nfcp_text_len(rtos_task_name(task), text_max - 1);
            memcpy(text, rtos_task_name(task), task_len);
            text[task_len] = '\t';
            msg_len = nfcp_text_len(message, text_max - task_len - 1);
            memcpy(&text[task_len + 1], message, msg_len);

            len += nfcp_cls_mgmt_pkt_log_message_pack(
                &nfcp->tx_buffer[len],
                NFCP_PACKET_BUFFER_SIZE - len,
                &(const nfcp_cls_mgmt_pkt_log_message_t) {
                    .context = 0,
                    .text = (const char *) text,
                    .text_len = task_len + 1 + msg_len,
                });

            nfcp_tx_packet(nfcp, nfcp->tx_buffer, len);
            nfcp_tx_give(nfcp);
        }
    }
}
