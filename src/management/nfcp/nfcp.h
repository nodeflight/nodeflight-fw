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

#pragma once

#include <stdint.h>
#include <string.h>
#include "core/interface_types.h"

#include "integration/rtos.h"

#include "management/nfcp/nfcp_armed.h"
#include "management/nfcp/nfcp_pkt.h"

/* Protocol version of docs/nfcp-specification.md */
#define NFCP_VERSION 1

#define NFCP_MAX_PACKET_LENGTH 128
/* The frame of a full packet: the CRC appended, every byte escaped, then the frame delimiter */
#define NFCP_PACKET_BUFFER_SIZE ((NFCP_MAX_PACKET_LENGTH + 2) * 2 + 1)

/* NFCP_SIM: the build has the class SIM (nfcp.pbb), whose number is the highest */
#ifdef NFCP_SIM
#define NFCP_MAX_CLASSES 7
#else
#define NFCP_MAX_CLASSES 6
#endif

/* The status byte that starts every response of the classes from FILE on, section 6 of the specification */
typedef enum nfcp_status_s {
    NFCP_STATUS_OK = 0,
    NFCP_STATUS_INVALID = 1,
    NFCP_STATUS_NOT_FOUND = 2,
    NFCP_STATUS_EXISTS = 3,
    NFCP_STATUS_READ_ONLY = 4,
    NFCP_STATUS_DENIED = 5,
    NFCP_STATUS_BUSY = 6,
    NFCP_STATUS_NOT_OPEN = 7,
    NFCP_STATUS_RANGE = 8,
    NFCP_STATUS_TYPE = 9,
    NFCP_STATUS_CHECKSUM = 10,
    NFCP_STATUS_IO = 11,
    NFCP_STATUS_FULL = 12,
    NFCP_STATUS_NO_SESSION = 13,
    NFCP_STATUS_BLOCKED = 14
} nfcp_status_t;

typedef struct nfcp_s nfcp_t;
typedef struct nfcp_operation_s nfcp_operation_t;
typedef struct nfcp_cls_s nfcp_cls_t;

typedef enum nfcp_op_status_s {
    NFCP_OP_STATUS_SUCCESS = 0,
    NFCP_OP_STATUS_INVALID_OP,
    NFCP_OP_STATUS_ERROR
} nfcp_op_status_t;

typedef nfcp_op_status_t (*nfcp_operation_handler_t)(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

/* During the load; returns 0, or -1 after reporting an error */
typedef int (*nfcp_cls_init_t)(
    nfcp_t *nfcp,
    void *cls_storage);

typedef void (*nfcp_cls_reset_t)(
    nfcp_t *nfcp,
    void *cls_storage);

struct nfcp_s {
    if_serial_handle_t if_ser;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(NFCP) task_stack;
    rtos_tick_t session_end_time;

    /*
     * The prohibit-write input, a link: read at each request, as the configuration drives it in flight. NULL until a
     * link to a module output resolves.
     */
    const bool *prohibit_write;

    /* Recursive sempaphore. Can be taken from the same task prior to transmission, to also guard tx_buffer */
    rtos_recursive_mutex_t tx_mutex;

    uint8_t rx_buffer[NFCP_PACKET_BUFFER_SIZE];
    uint8_t tx_buffer[NFCP_PACKET_BUFFER_SIZE];

    /*
     * The previous request and its reply, header and payload, for a request that the host repeats (specification
     * section 5.7). Used by the task of the instance alone. A reply length of 0 stands for no stored reply.
     */
    uint8_t last_request[NFCP_MAX_PACKET_LENGTH];
    uint8_t last_reply[NFCP_MAX_PACKET_LENGTH];
    uint8_t last_request_len;
    uint8_t last_reply_len;

    /* NULL for a class without storage */
    void *class_storage[NFCP_MAX_CLASSES];
};

struct nfcp_operation_s {
    nfcp_operation_handler_t handler;
    bool handle_call;
    bool handle_info;
};

struct nfcp_cls_s {
    uint8_t cls_id;
    nfcp_cls_init_t init;
    nfcp_cls_reset_t reset;
    uint16_t num_ops;
    const nfcp_operation_t *ops;
};

/**
 * Handle the packet of len bytes in rx_buffer, header and payload as decoded from its frame
 *
 * Called by the task of the instance. Drops a packet above NFCP_MAX_PACKET_LENGTH. A call equal to the previous one
 * gets the stored reply and is not executed.
 */
void nfcp_handle_packet(
    nfcp_t *nfcp,
    int len);

/**
 * Send a packet
 *
 * Stores a call response as the reply to the last request; only the task of the instance sends those.
 *
 * @return 0 on success, negative on error
 */
int nfcp_tx_packet(
    nfcp_t *nfcp,
    uint8_t *buf,
    int len);

/**
 * Send a abort sequence
 *
 * Send a sequence to abort the packet and get the receiver into known state for accepting a new packet
 *
 * @return 0 on success, negative on error
 */
int nfcp_tx_abort(nfcp_t *nfcp);

/**
 * Take TX mutex
 */
int nfcp_tx_take(nfcp_t *nfcp);

/**
 * Give TX mutex
 */
void nfcp_tx_give(nfcp_t *nfcp);

/**
 * Reset a NFCP connection
 *
 * Resetting the connection clears all ongoing operations and the stored reply, and resets the current session ID
 */
void nfcp_reset(nfcp_t *nfcp);

/**
 * Refresh NFCP session timeout
 *
 * Needs to be called within 5 seconds to keep NFCP session active. If not, the session will be reset
 *
 * Intended to be called every second
 */
void nfcp_refresh_session(nfcp_t *nfcp);

/**
 * Returns true while the prohibit-write input or a valid permit blocks PARAM SET, MGMT RESET and MGMT BOOTLOADER
 * (specification, section 6)
 *
 * An unresolved link blocks: a link to a module output resolves only at the end of the load, and does not resolve
 * after a stop before that.
 */
static inline bool nfcp_write_prohibited(
    const nfcp_t *nfcp)
{
    return nfcp->prohibit_write == NULL || *nfcp->prohibit_write || nfcp_armed_is_any();
}

/**
 * Returns the length of a text, at most max
 */
static inline uint16_t nfcp_text_len(
    const char *text,
    uint16_t max)
{
    /* strlen() instead of a loop bounded by max, which the compiler unrolls */
    size_t len = strlen(text);

    return (len < max) ? (uint16_t) len : max;
}

/**
 * Writes the packet header to tx_buf, the start of a tx buffer of NFCP_PACKET_BUFFER_SIZE bytes
 *
 * A call header carries seq_nr; an information header has none.
 *
 * @return length of header
 */
static inline int nfcp_set_header(
    uint8_t *tx_buf,
    uint8_t cls,
    uint8_t op,
    bool is_call,
    bool is_resp,
    uint8_t seq_nr)
{
    if (is_call) {
        return nfcp_pkt_hdr_call_pack(
            tx_buf,
            NFCP_PACKET_BUFFER_SIZE,
            &(const nfcp_pkt_hdr_call_t) {
                .cls = cls,
                .is_call = 1,
                .is_resp = is_resp,
                .op = op,
                .seq_nr = seq_nr,
            });
    } else {
        return nfcp_pkt_hdr_info_pack(
            tx_buf,
            NFCP_PACKET_BUFFER_SIZE,
            &(const nfcp_pkt_hdr_info_t) {
                .cls = cls,
                .is_call = 0,
                .is_resp = is_resp,
                .op = op,
            });
    }
}
