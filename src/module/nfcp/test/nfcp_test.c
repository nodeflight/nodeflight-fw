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
 * Checks the example packets of classes MGMT, CAP and STATE in docs/nfcp-specification.md section 10 against the
 * packet codecs and the framing of the firmware: each packet is built with the codecs and compared, framed and
 * compared, and unframed again. The handlers of STATE run on the example requests and on further cases, on the real
 * identity, scheduler and heap of the build, and send through the real transmission of nfcp.c to a serial port that
 * keeps what it is given.
 *
 * The tests run in a task of the RTOS, as the handlers do on a device: the mutexes of the scheduler and of the
 * transmission need a running scheduler. The schedules are never triggered, so their timing stays 0. The build ID
 * and the commit are those of the test program, so the expected identity takes them from core/identity.h;
 * nfcp_identity_commit() is checked on its own with fixed commits.
 */

#include "module/nfcp/nfcp.h"
#include "module/nfcp/nfcp_frame.h"
#include "module/nfcp/nfcp_cls_mgmt.h"
#include "module/nfcp/nfcp_cls_mgmt_pkt.h"
#include "module/nfcp/nfcp_cls_cap.h"
#include "module/nfcp/nfcp_cls_cap_pkt.h"
#include "module/nfcp/nfcp_cls_state.h"
#include "module/nfcp/nfcp_cls_state_pkt.h"
#include "module/nfcp/nfcp_identity.h"
#include "core/identity.h"
#include "core/scheduler.h"
#include "integration/heap.h"
#include "integration/rtos.h"
#include "lib/crc.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    /* Hex bytes, as in the specification */
    const char *packet;
    const char *frame;
    /* Writes the packet with the codecs of the firmware; returns its length */
    int (*build)(uint8_t *buf);
} nfcp_test_example_t;

/* Identity of E2 */
#define NFCP_TEST_COMMIT        "e9b8b8853e578bbf5937cb75c483d05789c315a1"
#define NFCP_TEST_CONFIG_DIGEST "6bb40bca0225c9a38ba6abc19e3abe1bf994361bf2dea045f8af24c9cd621a0f"

/**
 * Parses hex digits, pairs optionally separated by spaces and newlines
 *
 * @return the number of bytes
 */
static int nfcp_test_hex(
    uint8_t *dst,
    const char *hex)
{
    int len = 0;
    unsigned int byte;

    while (*hex != '\0') {
        if (*hex == ' ' || *hex == '\n') {
            hex++;
        } else {
            sscanf(hex, "%2x", &byte);
            dst[len++] = (uint8_t) byte;
            hex += 2;
        }
    }
    return len;
}

static int nfcp_test_text(
    uint8_t *dst,
    const char *text)
{
    memcpy(dst, text, strlen(text));
    return (int) strlen(text);
}

static int nfcp_test_session_req(
    uint8_t *buf,
    uint8_t seq_nr,
    uint32_t session_id)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_SESSION_ID, true, false, seq_nr);
    return len + nfcp_cls_mgmt_pkt_session_id_req_pack(&buf[len], NFCP_CLS_MGMT_PKT_SESSION_ID_REQ_LEN,
        &(const nfcp_cls_mgmt_pkt_session_id_req_t) {
        .session_id = session_id
    });
}

static int nfcp_test_e1(
    uint8_t *buf)
{
    return nfcp_test_session_req(buf, 1, 0x1234abcd);
}

static int nfcp_test_e2(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_SESSION_ID, true, true, 1);
    int i;

    len += nfcp_cls_mgmt_pkt_session_info_pack(&buf[len], NFCP_CLS_MGMT_PKT_SESSION_INFO_LEN,
        &(const nfcp_cls_mgmt_pkt_session_info_t) {
        .version = NFCP_VERSION,
        .max_packet = NFCP_MAX_PACKET_LENGTH
    });
    len += nfcp_pkt_identity_pack(&buf[len], NFCP_PKT_IDENTITY_LEN, &(const nfcp_pkt_identity_t) {
        .load_state = IDENTITY_LOAD_COMPLETE,
        .flags = NFCP_IDENTITY_FLAG_COMMIT,
        .build_id_len = 20
    });
    for (i = 0; i < 20; i++) {
        buf[len++] = (uint8_t) (0x10 + i);
    }
    len += nfcp_test_hex(&buf[len], NFCP_TEST_COMMIT);
    len += nfcp_test_hex(&buf[len], NFCP_TEST_CONFIG_DIGEST);
    memset(&buf[len], 0, 32);
    return len + 32;
}

static int nfcp_test_e3(
    uint8_t *buf)
{
    return nfcp_test_session_req(buf, 2, 0x1234abcd);
}

static int nfcp_test_e4(
    uint8_t *buf)
{
    return nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_SESSION_ID, true, true, 2);
}

static int nfcp_test_e5(
    uint8_t *buf)
{
    return nfcp_test_session_req(buf, 3, 0);
}

static int nfcp_test_e6(
    uint8_t *buf)
{
    return nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_SESSION_ID, true, true, 3);
}

static int nfcp_test_e7(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_LOG_MESSAGE, false, false, 0);
    len += nfcp_cls_mgmt_pkt_log_message_pack(&buf[len], NFCP_CLS_MGMT_PKT_LOG_MESSAGE_LEN,
        &(const nfcp_cls_mgmt_pkt_log_message_t) {
        .context = 0
    });
    return len + nfcp_test_text(&buf[len], "main\tload: complete");
}

static int nfcp_test_e8(
    uint8_t *buf)
{
    return nfcp_set_header(buf, 63, 0, true, false, 4);
}

static int nfcp_test_e9(
    uint8_t *buf)
{
    /* As nfcp_task() rejects a packet: the rejected header in call layout */
    int len = nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_INVALID_CLASS, false, false, 0);
    return len + nfcp_pkt_hdr_call_pack(&buf[len], NFCP_PKT_HDR_CALL_LEN, &(const nfcp_pkt_hdr_call_t) {
        .cls = 63, .is_call = 1, .is_resp = 0, .op = 0, .seq_nr = 4
    });
}

static int nfcp_test_e10(
    uint8_t *buf)
{
    return nfcp_set_header(buf, NFCP_CLS_CAP, NFCP_CLS_CAP_GET_INFO, true, false, 5);
}

static int nfcp_test_e11(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_CAP, NFCP_CLS_CAP_GET_INFO, true, true, 5);
    len += nfcp_cls_cap_pkt_info_resp_pack(&buf[len], NFCP_CLS_CAP_PKT_INFO_RESP_LEN,
        &(const nfcp_cls_cap_pkt_info_resp_t) {
        .rs_count = 162, .pp_count = 191, .md_count = 15, .cpu_mhz = 216
    });
    return len + nfcp_test_text(&buf[len], "nodeflight-stm32f722xe");
}

static int nfcp_test_obj_ref(
    uint8_t *buf,
    bool is_resp)
{
    int len = nfcp_set_header(buf, NFCP_CLS_CAP, NFCP_CLS_CAP_GET_MD, true, is_resp, 6);
    return len + nfcp_cls_cap_pkt_obj_ref_pack(&buf[len], NFCP_CLS_CAP_PKT_OBJ_REF_LEN,
        &(const nfcp_cls_cap_pkt_obj_ref_t) {
        .obj_id = 2, .field_type = 1, .field_idx = 0
    });
}

static int nfcp_test_e12(
    uint8_t *buf)
{
    return nfcp_test_obj_ref(buf, false);
}

static int nfcp_test_e13(
    uint8_t *buf)
{
    int len = nfcp_test_obj_ref(buf, true);
    len += nfcp_cls_cap_pkt_md_arg_pack(&buf[len], NFCP_CLS_CAP_PKT_MD_ARG_LEN, &(const nfcp_cls_cap_pkt_md_arg_t) {
        .mode = 0, .type = 0, .subtype = 2
    });
    return len + nfcp_test_text(&buf[len], "serial");
}

static int nfcp_test_e14(
    uint8_t *buf)
{
    return nfcp_set_header(buf, NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_LOAD, true, false, 7);
}

static int nfcp_test_e15(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_LOAD, true, true, 7);
    static const char text[] = "/ext/nf/main.cfg\0Unknown type foo";
    return len + nfcp_cls_state_pkt_load_resp_pack(&buf[len], NFCP_MAX_PACKET_LENGTH - len,
        &(const nfcp_cls_state_pkt_load_resp_t) {
        .status = NFCP_STATUS_OK,
        .state = IDENTITY_LOAD_STOP_CONFIG,
        .line = 12,
        .text = text,
        .text_len = sizeof(text) - 1
    });
}

static int nfcp_test_e16(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_SCHEDULE, true, false, 8);
    return len + nfcp_cls_state_pkt_schedule_req_pack(&buf[len], NFCP_CLS_STATE_PKT_SCHEDULE_REQ_LEN,
        &(const nfcp_cls_state_pkt_schedule_req_t) {
        .index = 0
    });
}

static int nfcp_test_e17(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_SCHEDULE, true, true, 8);
    return len + nfcp_cls_state_pkt_schedule_resp_pack(&buf[len], NFCP_MAX_PACKET_LENGTH - len,
        &(const nfcp_cls_state_pkt_schedule_resp_t) {
        .status = NFCP_STATUS_OK,
        .count = 1,
        .runs = 4000,
        .period_last_us = 1000,
        .period_max_us = 1012,
        .exec_last_us = 37,
        .exec_max_us = 52,
        .name = "ctrl",
        .name_len = 4
    });
}

static const nfcp_test_example_t nfcp_test_examples[] = {
    {"E1", "02 00 01 12 34 ab cd", "02 00 01 12 34 ab cd ec 7d 5d 7e", nfcp_test_e1},
    {"E2",
     "03 00 01 01 00 80 01 01 14 10 11 12 13 14 15 16\n"
     "17 18 19 1a 1b 1c 1d 1e 1f 20 21 22 23 e9 b8 b8\n"
     "85 3e 57 8b bf 59 37 cb 75 c4 83 d0 57 89 c3 15\n"
     "a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab c1 9e 3a be\n"
     "1b f9 94 36 1b f2 de a0 45 f8 af 24 c9 cd 62 1a\n"
     "0f 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00\n"
     "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00\n"
     "00",
     "03 00 01 01 00 80 01 01 14 10 11 12 13 14 15 16\n"
     "7d 37 18 7d 39 1a 1b 1c 1d 1e 1f 20 21 22 23 e9\n"
     "b8 b8 85 3e 57 8b bf 59 37 cb 75 c4 83 d0 57 89\n"
     "c3 15 a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab c1 9e\n"
     "3a be 1b f9 94 36 1b f2 de a0 45 f8 af 24 c9 cd\n"
     "62 1a 0f 00 00 00 00 00 00 00 00 00 00 00 00 00\n"
     "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00\n"
     "00 00 00 c0 7d 5d 7e",
     nfcp_test_e2},
    {"E3", "02 00 02 12 34 ab cd", "02 00 02 12 34 ab cd 02 af 7e", nfcp_test_e3},
    {"E4", "03 00 02", "03 00 02 79 12 7e", nfcp_test_e4},
    {"E5", "02 00 03 00 00 00 00", "02 00 03 00 00 00 00 8e 31 7e", nfcp_test_e5},
    {"E6", "03 00 03", "03 00 03 69 33 7e", nfcp_test_e6},
    {"E7",
     "00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f\n"
     "6d 70 6c 65 74 65",
     "00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f\n"
     "6d 70 6c 65 74 65 a4 b1 7e",
     nfcp_test_e7},
    {"E8", "fe 00 04", "fe 00 04 b8 d7 7e", nfcp_test_e8},
    {"E9", "00 02 fe 00 04", "00 02 fe 00 04 55 bf 7e", nfcp_test_e9},
    {"E10", "06 00 05", "06 00 05 e2 05 7e", nfcp_test_e10},
    {"E11",
     "07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66\n"
     "6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78\n"
     "65",
     "07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66\n"
     "6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78\n"
     "65 4a a5 7e",
     nfcp_test_e11},
    {"E12", "06 03 06 00 02 01 00 00", "06 03 06 00 02 01 00 00 0f f0 7e", nfcp_test_e12},
    {"E13",
     "07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61\n"
     "6c",
     "07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61\n"
     "6c 2b f9 7e",
     nfcp_test_e13},
    {"E14", "12 01 07", "12 01 07 6e d5 7e", nfcp_test_e14},
    {"E15",
     "13 01 07 00 02 00 00 00 0c 2f 65 78 74 2f 6e 66\n"
     "2f 6d 61 69 6e 2e 63 66 67 00 55 6e 6b 6e 6f 77\n"
     "6e 20 74 79 70 65 20 66 6f 6f",
     "13 01 07 00 02 00 00 00 0c 2f 65 78 74 2f 6e 66\n"
     "2f 6d 61 69 6e 2e 63 66 67 00 55 6e 6b 6e 6f 77\n"
     "6e 20 74 79 70 65 20 66 6f 6f 36 bd 7e",
     nfcp_test_e15},
    {"E16", "12 03 08 00 00", "12 03 08 00 00 72 a4 7e", nfcp_test_e16},
    {"E17",
     "13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00\n"
     "03 f4 00 00 00 25 00 00 00 34 63 74 72 6c",
     "13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00\n"
     "03 f4 00 00 00 25 00 00 00 34 63 74 72 6c b1 f3\n"
     "7e",
     nfcp_test_e17},
};

TEST nfcp_test_crc_check_value(
    void)
{
    /* The check value of CRC-16/XMODEM, section 4.1 */
    ASSERT_EQ_FMT(0x31c3, crc16((const uint8_t *) "123456789", 9, 0, CRC16_POLY_CCITT), "0x%04x");
    PASS();
}

/**
 * Compares a packet with the hex bytes of the specification
 */
static enum greatest_test_res nfcp_test_compare(
    const char *expected_hex,
    const uint8_t *got,
    int got_len)
{
    uint8_t expected[NFCP_PACKET_BUFFER_SIZE];
    int expected_len = nfcp_test_hex(expected, expected_hex);

    ASSERT_EQ(expected_len, got_len);
    ASSERT_MEM_EQ(expected, got, (size_t) got_len);
    PASS();
}

TEST nfcp_test_example_codec(
    const nfcp_test_example_t *ex)
{
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];
    int len = ex->build(buf);

    CHECK_CALL(nfcp_test_compare(ex->packet, buf, len));
    PASS();
}

TEST nfcp_test_example_frame(
    const nfcp_test_example_t *ex)
{
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];
    int len = nfcp_frame_encode(buf, nfcp_test_hex(buf, ex->packet));

    CHECK_CALL(nfcp_test_compare(ex->frame, buf, len));
    PASS();
}

TEST nfcp_test_example_unframe(
    const nfcp_test_example_t *ex)
{
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];
    int len = nfcp_frame_decode(buf, nfcp_test_hex(buf, ex->frame));

    CHECK_CALL(nfcp_test_compare(ex->packet, buf, len));
    PASS();
}

TEST nfcp_test_example_header(
    const nfcp_test_example_t *ex)
{
    uint8_t packet[NFCP_PACKET_BUFFER_SIZE];
    int packet_len = nfcp_test_hex(packet, ex->packet);
    nfcp_pkt_hdr_info_t hdr;

    ASSERT_GTE(nfcp_pkt_hdr_info_unpack(&hdr, packet, packet_len), 0);
    /* Byte 0 is class << 2 | call << 1 | resp */
    ASSERT_EQ(packet[0] >> 2, hdr.cls);
    ASSERT_EQ((packet[0] >> 1) & 1, hdr.is_call);
    ASSERT_EQ(packet[0] & 1, hdr.is_resp);
    ASSERT_EQ(packet[1], hdr.op);
    PASS();
}

typedef struct {
    const char *name;
    const char *frame;
} nfcp_test_drop_t;

/* Frames that the receiver drops */
static const nfcp_test_drop_t nfcp_test_drops[] = {
    {"empty", "7e"},
    {"abort", "02 00 01 12 34 ab cd ec 7d 7e"},         /* E1 cut by the abort sequence */
    {"crc", "02 00 01 12 34 ab cd ec 7d 5c 7e"},        /* E1 with a wrong CRC */
    {"short", "03 7e"},                                 /* Shorter than the CRC */
};

TEST nfcp_test_drop(
    const nfcp_test_drop_t *drop)
{
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];

    ASSERTm(drop->frame, nfcp_frame_decode(buf, nfcp_test_hex(buf, drop->frame)) < 0);
    PASS();
}

/* The NFCP instance of the handlers, on a serial port that keeps the frames it is given in nfcp_test_sent */
static uint8_t nfcp_test_sent[NFCP_PACKET_BUFFER_SIZE];
static int nfcp_test_sent_len;

static int nfcp_test_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    if (bytes > (int) sizeof(nfcp_test_sent) - nfcp_test_sent_len) {
        bytes = (int) sizeof(nfcp_test_sent) - nfcp_test_sent_len;
    }
    memcpy(&nfcp_test_sent[nfcp_test_sent_len], buf, (size_t) bytes);
    nfcp_test_sent_len += bytes;
    return bytes;
}

static if_serial_t nfcp_test_serial = {
    .tx_write = nfcp_test_tx_write
};

static nfcp_t nfcp_test_nfcp = {
    .if_ser = &nfcp_test_serial
};

/**
 * Runs the handler of a request packet of class STATE, and unframes the packet it sends into sent
 */
static enum greatest_test_res nfcp_test_run(
    const uint8_t *request,
    int request_len,
    uint8_t *sent,
    int *sent_len)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    nfcp_pkt_hdr_call_t hdr;

    memcpy(req, request, (size_t) request_len);
    ASSERT_GTE(nfcp_pkt_hdr_call_unpack(&hdr, req, request_len), 0);
    ASSERT_EQ(NFCP_CLS_STATE, hdr.cls);
    ASSERT(hdr.is_call && !hdr.is_resp);
    ASSERT_GT(nfcp_cls_state.num_ops, hdr.op);

    nfcp_test_sent_len = 0;
    ASSERT_EQ(NFCP_OP_STATUS_SUCCESS, nfcp_cls_state.ops[hdr.op].handler(&nfcp_test_nfcp, NULL, true, hdr.seq_nr,
        &req[NFCP_PKT_HDR_CALL_LEN], request_len - NFCP_PKT_HDR_CALL_LEN));

    memcpy(sent, nfcp_test_sent, (size_t) nfcp_test_sent_len);
    *sent_len = nfcp_frame_decode(sent, nfcp_test_sent_len);
    ASSERTm("Invalid frame of response", *sent_len >= 0);
    ASSERT_GTE(NFCP_MAX_PACKET_LENGTH, *sent_len);
    PASS();
}

/**
 * Runs the handler of a request packet of class STATE, and compares the packet it sends with the expected one
 */
static enum greatest_test_res nfcp_test_handle(
    const uint8_t *request,
    int request_len,
    const uint8_t *expected,
    int expected_len)
{
    uint8_t sent[NFCP_PACKET_BUFFER_SIZE];
    int len;

    CHECK_CALL(nfcp_test_run(request, request_len, sent, &len));
    ASSERT_EQ(expected_len, len);
    ASSERT_MEM_EQ(expected, sent, (size_t) len);
    PASS();
}

/**
 * nfcp_test_handle() on hex bytes
 */
static enum greatest_test_res nfcp_test_handle_hex(
    const char *request,
    const char *expected)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    uint8_t exp[NFCP_PACKET_BUFFER_SIZE];
    int req_len = nfcp_test_hex(req, request);
    int exp_len = nfcp_test_hex(exp, expected);

    CHECK_CALL(nfcp_test_handle(req, req_len, exp, exp_len));
    PASS();
}

/* The configuration of E2, as the loader splits it */
static char *const nfcp_test_config[] = {"per", "console", "host_stdio"};

/**
 * Starts a load of the configuration of E2
 */
static void nfcp_test_load(
    void)
{
    identity_init();
    identity_config_line(3, nfcp_test_config);
}

/* The stop of E15 */
static void nfcp_test_load_stop_e15(
    void)
{
    nfcp_test_load();
    identity_load_stop_config("/ext/nf/main.cfg", 12, "Unknown type foo");
}

/* The identity block of E2 from its offset 6, with the build ID and the commit of the test program */
#define NFCP_TEST_E2_IDENTITY 6

/**
 * Writes the response to GET_IDENTITY with sequence number seq_nr, in load state 1 as in E2, or in state 0 without
 * the config digest
 *
 * @return the length of the packet
 */
static int nfcp_test_identity(
    uint8_t *dst,
    uint8_t seq_nr,
    bool loading)
{
    uint8_t e2[NFCP_PACKET_BUFFER_SIZE];
    uint8_t *block = &dst[NFCP_PKT_HDR_CALL_LEN + 1];
    const char *commit = identity_get_commit();
    const uint8_t *build_id;
    uint8_t build_id_len = identity_get_build_id(&build_id);
    char commit_hex[2 * NFCP_IDENTITY_COMMIT_SIZE + 1];
    size_t digits = strspn(commit, "0123456789abcdef");

    nfcp_test_hex(e2, nfcp_test_examples[1].packet);
    dst[0] = NFCP_CLS_STATE << 2 | 3;
    dst[1] = NFCP_CLS_STATE_OP_GET_IDENTITY;
    dst[2] = seq_nr;
    dst[3] = NFCP_STATUS_OK;
    memcpy(block, &e2[NFCP_TEST_E2_IDENTITY], NFCP_IDENTITY_LEN);

    /* Build ID: at offset 3, its length at 2 */
    block[2] = build_id_len;
    memcpy(&block[3], build_id, build_id_len);

    /* Commit: at offset 23; flag bit 0 for 40 hex digits, bit 1 with -dirty after them */
    memset(&block[23], 0, NFCP_IDENTITY_COMMIT_SIZE);
    block[1] = 0;
    if (digits == 2 * NFCP_IDENTITY_COMMIT_SIZE && (commit[digits] == '\0' || strcmp(&commit[digits], "-dirty") == 0)) {
        memcpy(commit_hex, commit, digits);
        commit_hex[digits] = '\0';
        nfcp_test_hex(&block[23], commit_hex);
        block[1] = (commit[digits] == '\0') ? NFCP_IDENTITY_FLAG_COMMIT :
            NFCP_IDENTITY_FLAG_COMMIT | NFCP_IDENTITY_FLAG_DIRTY;
    }

    /* Config digest: at offset 43 */
    if (loading) {
        block[0] = IDENTITY_LOAD_RUNNING;
        memset(&block[43], 0, NFCP_IDENTITY_DIGEST_SIZE);
    }
    return NFCP_PKT_HDR_CALL_LEN + 1 + NFCP_IDENTITY_LEN;
}

TEST nfcp_test_get_identity(
    void)
{
    uint8_t req[] = {0x12, 0x00, 0x21};
    uint8_t expected[NFCP_PACKET_BUFFER_SIZE];
    const uint8_t *build_id;

    /* GNU ld writes 20 bytes for --build-id=sha1, the size of the field */
    ASSERT_EQ(NFCP_IDENTITY_BUILD_ID_SIZE, identity_get_build_id(&build_id));
    nfcp_test_load();
    identity_load_complete();
    CHECK_CALL(nfcp_test_handle(req, sizeof(req), expected, nfcp_test_identity(expected, 0x21, false)));
    PASS();
}

TEST nfcp_test_get_identity_loading(
    void)
{
    uint8_t req[] = {0x12, 0x00, 0x23};
    uint8_t expected[NFCP_PACKET_BUFFER_SIZE];

    nfcp_test_load();
    CHECK_CALL(nfcp_test_handle(req, sizeof(req), expected, nfcp_test_identity(expected, 0x23, true)));
    PASS();
}

TEST nfcp_test_get_identity_payload(
    void)
{
    CHECK_CALL(nfcp_test_handle_hex("12 00 22 00", "13 00 22 01"));
    PASS();
}

typedef struct {
    const char *name;
    const char *commit;
    uint8_t flags;
    /* The commit field, as hex */
    const char *field;
} nfcp_test_commit_t;

#define NFCP_TEST_NO_COMMIT "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00"

static const nfcp_test_commit_t nfcp_test_commits[] = {
    {"clean", NFCP_TEST_COMMIT, NFCP_IDENTITY_FLAG_COMMIT, NFCP_TEST_COMMIT},
    {"dirty", NFCP_TEST_COMMIT "-dirty", NFCP_IDENTITY_FLAG_COMMIT | NFCP_IDENTITY_FLAG_DIRTY, NFCP_TEST_COMMIT},
    /* A commit that is no hex: no commit */
    {"unknown", "unknown", 0, NFCP_TEST_NO_COMMIT},
    /* One digit short, after the field is partly written */
    {"short", "e9b8b8853e578bbf5937cb75c483d05789c315a", 0, NFCP_TEST_NO_COMMIT},
};

TEST nfcp_test_commit(
    const nfcp_test_commit_t *test)
{
    uint8_t field[NFCP_IDENTITY_COMMIT_SIZE] = {0};
    uint8_t expected[NFCP_IDENTITY_COMMIT_SIZE];

    nfcp_test_hex(expected, test->field);
    ASSERT_EQ_FMT(test->flags, nfcp_identity_commit(field, test->commit), "0x%02x");
    ASSERT_MEM_EQ(expected, field, sizeof(field));
    PASS();
}

TEST nfcp_test_get_load_e15(
    void)
{
    nfcp_test_load_stop_e15();
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_examples[13].packet, nfcp_test_examples[14].packet));
    PASS();
}

TEST nfcp_test_get_load_running(
    void)
{
    nfcp_test_load();
    CHECK_CALL(nfcp_test_handle_hex("12 01 30", "13 01 30 00 00 00 00 00 00"));
    PASS();
}

TEST nfcp_test_get_load_complete(
    void)
{
    nfcp_test_load();
    identity_load_complete();
    CHECK_CALL(nfcp_test_handle_hex("12 01 31", "13 01 31 00 01 00 00 00 00"));
    PASS();
}

TEST nfcp_test_get_load_link(
    void)
{
    nfcp_test_load();
    identity_load_stop_link("No link x.y");
    CHECK_CALL(nfcp_test_handle_hex("12 01 32", "13 01 32 00 03 00 00 00 00 00 4e 6f 20 6c 69 6e 6b 20 78 2e 79"));
    PASS();
}

TEST nfcp_test_get_load_payload(
    void)
{
    CHECK_CALL(nfcp_test_handle_hex("12 01 33 00", "13 01 33 01"));
    PASS();
}

/* 47 characters, the longest reason */
#define NFCP_TEST_REASON_47 "Reason of forty-seven characters, the longest.."

TEST nfcp_test_get_load_long_path(
    void)
{
    static char path[201];
    char expected[4 * NFCP_MAX_PACKET_LENGTH];
    int i;

    /* A path too long for the packet is cut at its end, so the reason fits */
    memset(path, 'p', sizeof(path) - 1);
    nfcp_test_load();
    identity_load_stop_config(path, 0x01020304, NFCP_TEST_REASON_47);
    i = snprintf(expected, sizeof(expected), "13 01 34 00 02 01 02 03 04");
    for (; i < 3 * (9 + 71) - 1; i += 3) {
        memcpy(&expected[i], " 70", 4);
    }
    i += snprintf(&expected[i], sizeof(expected) - (size_t) i, " 00");
    for (const char *c = NFCP_TEST_REASON_47; *c != '\0'; c++) {
        i += snprintf(&expected[i], sizeof(expected) - (size_t) i, " %02x", *c);
    }
    CHECK_CALL(nfcp_test_handle_hex("12 01 34", expected));
    PASS();
}

/**
 * Writes v as 4 bytes, MSB first
 */
static void nfcp_test_u32(
    uint8_t *dst,
    uint32_t v)
{
    dst[0] = (uint8_t) (v >> 24);
    dst[1] = (uint8_t) (v >> 16);
    dst[2] = (uint8_t) (v >> 8);
    dst[3] = (uint8_t) v;
}

/**
 * Reads 4 bytes, MSB first
 */
static uint32_t nfcp_test_get_u32(
    const uint8_t *src)
{
    return (uint32_t) src[0] << 24 | (uint32_t) src[1] << 16 | (uint32_t) src[2] << 8 | src[3];
}

TEST nfcp_test_get_health(
    void)
{
    uint8_t req[] = {0x12, 0x02, 0x40};
    uint8_t expected[16] = {0x13, 0x02, 0x40, 0x00};
    uint8_t sent[NFCP_PACKET_BUFFER_SIZE];
    int len;
    uint32_t before;
    uint32_t after;
    uint32_t uptime;

    /* The heap holds the RTOS objects of the test */
    ASSERT_GT(heap_get_size(), heap_get_usage());
    ASSERT_GT(heap_get_usage(), 0);
    nfcp_test_u32(&expected[8], heap_get_size());
    nfcp_test_u32(&expected[12], heap_get_usage());

    /* The uptime runs: it lies between the reads of the tick count before and after */
    before = rtos_ticks_to_ms(rtos_tick_count());
    CHECK_CALL(nfcp_test_run(req, sizeof(req), sent, &len));
    after = rtos_ticks_to_ms(rtos_tick_count());
    ASSERT_EQ(sizeof(expected), len);
    uptime = nfcp_test_get_u32(&sent[4]);
    ASSERT_GTE(uptime, before);
    ASSERT_GTE(after, uptime);
    memcpy(&expected[4], &sent[4], 4);
    ASSERT_MEM_EQ(expected, sent, sizeof(expected));
    PASS();
}

TEST nfcp_test_get_health_payload(
    void)
{
    CHECK_CALL(nfcp_test_handle_hex("12 02 41 01 02", "13 02 41 01"));
    PASS();
}

TEST nfcp_test_get_schedule_none(
    void)
{
    ASSERT_EQ(0, sc_get_count());
    CHECK_CALL(nfcp_test_handle_hex("12 03 55 00 00", "13 03 55 02"));
    PASS();
}

/* E17 with the timing of a schedule that has not run */
TEST nfcp_test_get_schedule_e16(
    void)
{
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_examples[15].packet,
        "13 03 08 00 00 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 63 74 72 6c"));
    PASS();
}

typedef struct {
    const char *name;
    const char *request;
    const char *response;
} nfcp_test_status_t;

/* Requests of GET_SCHEDULE answered by a status byte alone, with the schedule "ctrl" defined */
static const nfcp_test_status_t nfcp_test_schedule_status[] = {
    {"index_1_of_1", "12 03 50 00 01", "13 03 50 02"},
    {"index_256_of_1", "12 03 51 01 00", "13 03 51 02"},
    {"short", "12 03 52 00", "13 03 52 01"},
    {"long", "12 03 53 00 00 00", "13 03 53 01"},
};

TEST nfcp_test_get_schedule_status(
    const nfcp_test_status_t *test)
{
    CHECK_CALL(nfcp_test_handle_hex(test->request, test->response));
    PASS();
}

/* Index 0 is the schedule defined last: sc_define() prepends */
TEST nfcp_test_get_schedule_long_name(
    void)
{
    char expected[4 * NFCP_MAX_PACKET_LENGTH];
    int i;

    i = snprintf(expected, sizeof(expected), "13 03 54 00 00 02 00 00 00 00 00 00 00 00 00 00 00 00 "
        "00 00 00 00 00 00 00 00");
    for (; i < 3 * NFCP_MAX_PACKET_LENGTH - 1; i += 3) {
        memcpy(&expected[i], " 6e", 4);
    }
    CHECK_CALL(nfcp_test_handle_hex("12 03 54 00 00", expected));
    PASS();
}

TEST nfcp_test_get_schedule_second(
    void)
{
    CHECK_CALL(nfcp_test_handle_hex("12 03 56 00 01",
        "13 03 56 00 00 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 63 74 72 6c"));
    PASS();
}

TEST nfcp_test_get_chip_id(
    void)
{
    /* The native target has no chip ID */
    CHECK_CALL(nfcp_test_handle_hex("12 04 61", "13 04 61 00"));
    PASS();
}

TEST nfcp_test_get_chip_id_payload(
    void)
{
    CHECK_CALL(nfcp_test_handle_hex("12 04 62 00", "13 04 62 01"));
    PASS();
}

/* The response to GET_CHIP_ID of an STM32, which the native target has no ID for: the codec alone */
TEST nfcp_test_chip_id_stm32(
    void)
{
    static const uint8_t chip_id[12] = {
        0x2e, 0x00, 0x39, 0x00, 0x0b, 0x51, 0x37, 0x31, 0x34, 0x34, 0x30, 0x36
    };
    uint8_t buf[NFCP_MAX_PACKET_LENGTH];
    int len = nfcp_cls_state_pkt_chip_id_resp_pack(buf, sizeof(buf), &(const nfcp_cls_state_pkt_chip_id_resp_t) {
        .status = NFCP_STATUS_OK,
        .id = chip_id,
        .id_len = sizeof(chip_id)
    });

    CHECK_CALL(nfcp_test_compare("00 2e 00 39 00 0b 51 37 31 34 34 30 36", buf, len));
    PASS();
}

SUITE(nfcp_crc)
{
    RUN_TEST(nfcp_test_crc_check_value);
}

SUITE(nfcp_examples)
{
    size_t i;

    for (i = 0; i < sizeof(nfcp_test_examples) / sizeof(nfcp_test_examples[0]); i++) {
        greatest_set_test_suffix(nfcp_test_examples[i].name);
        RUN_TEST1(nfcp_test_example_codec, &nfcp_test_examples[i]);
        greatest_set_test_suffix(nfcp_test_examples[i].name);
        RUN_TEST1(nfcp_test_example_frame, &nfcp_test_examples[i]);
        greatest_set_test_suffix(nfcp_test_examples[i].name);
        RUN_TEST1(nfcp_test_example_unframe, &nfcp_test_examples[i]);
        greatest_set_test_suffix(nfcp_test_examples[i].name);
        RUN_TEST1(nfcp_test_example_header, &nfcp_test_examples[i]);
    }
}

SUITE(nfcp_drop)
{
    size_t i;

    for (i = 0; i < sizeof(nfcp_test_drops) / sizeof(nfcp_test_drops[0]); i++) {
        greatest_set_test_suffix(nfcp_test_drops[i].name);
        RUN_TEST1(nfcp_test_drop, &nfcp_test_drops[i]);
    }
}

SUITE(nfcp_identity)
{
    size_t i;

    for (i = 0; i < sizeof(nfcp_test_commits) / sizeof(nfcp_test_commits[0]); i++) {
        greatest_set_test_suffix(nfcp_test_commits[i].name);
        RUN_TEST1(nfcp_test_commit, &nfcp_test_commits[i]);
    }
}

/* Every test sets the load state it needs; the schedules are defined between the tests, as they cannot be removed */
SUITE(nfcp_state)
{
    static char long_name[201];
    size_t i;

    RUN_TEST(nfcp_test_get_identity);
    RUN_TEST(nfcp_test_get_identity_loading);
    RUN_TEST(nfcp_test_get_identity_payload);

    RUN_TEST(nfcp_test_get_load_e15);
    RUN_TEST(nfcp_test_get_load_running);
    RUN_TEST(nfcp_test_get_load_complete);
    RUN_TEST(nfcp_test_get_load_link);
    RUN_TEST(nfcp_test_get_load_payload);
    RUN_TEST(nfcp_test_get_load_long_path);

    RUN_TEST(nfcp_test_get_health);
    RUN_TEST(nfcp_test_get_health_payload);

    RUN_TEST(nfcp_test_get_schedule_none);
    sc_define("ctrl", 0);
    RUN_TEST(nfcp_test_get_schedule_e16);
    for (i = 0; i < sizeof(nfcp_test_schedule_status) / sizeof(nfcp_test_schedule_status[0]); i++) {
        greatest_set_test_suffix(nfcp_test_schedule_status[i].name);
        RUN_TEST1(nfcp_test_get_schedule_status, &nfcp_test_schedule_status[i]);
    }
    memset(long_name, 'n', sizeof(long_name) - 1);
    sc_define(long_name, 0);
    RUN_TEST(nfcp_test_get_schedule_long_name);
    RUN_TEST(nfcp_test_get_schedule_second);

    RUN_TEST(nfcp_test_get_chip_id);
    RUN_TEST(nfcp_test_get_chip_id_payload);
    RUN_TEST(nfcp_test_chip_id_stm32);
}

GREATEST_MAIN_DEFS();

static void nfcp_test_task(
    void *storage)
{
    nfcp_test_nfcp.tx_mutex = rtos_recursive_mutex_create();

    RUN_SUITE(nfcp_crc);
    RUN_SUITE(nfcp_examples);
    RUN_SUITE(nfcp_drop);
    RUN_SUITE(nfcp_identity);
    RUN_SUITE(nfcp_state);

    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, nfcp_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
