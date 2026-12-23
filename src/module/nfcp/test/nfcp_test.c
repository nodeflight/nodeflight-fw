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
 * compared, and unframed again. The handlers of STATE run on the example requests and on further cases, with stubs
 * of their data sources and of the transmission, and their responses are compared. Runs on the build machine;
 * exits with 0 when every check passes.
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
#include "platform/platform.h"
#include "lib/crc.h"

#include <stdio.h>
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

static int nfcp_test_compare(
    const char *name,
    const char *what,
    const uint8_t *got,
    int got_len,
    const uint8_t *expected,
    int expected_len)
{
    int i;

    if (got_len == expected_len && memcmp(got, expected, (size_t) got_len) == 0) {
        return 0;
    }
    printf("[test error]: %s, %s mismatch\n  got     ", name, what);
    for (i = 0; i < got_len; i++) {
        printf(" %02x", got[i]);
    }
    printf("\n  expected");
    for (i = 0; i < expected_len; i++) {
        printf(" %02x", expected[i]);
    }
    printf("\n");
    return -1;
}

static int nfcp_test_run(
    const nfcp_test_example_t *ex)
{
    uint8_t packet[NFCP_MAX_PACKET_LENGTH];
    uint8_t frame[NFCP_PACKET_BUFFER_SIZE];
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];
    int packet_len = nfcp_test_hex(packet, ex->packet);
    int frame_len = nfcp_test_hex(frame, ex->frame);
    int len;
    int status = 0;
    nfcp_pkt_hdr_info_t hdr;

    len = ex->build(buf);
    status |= nfcp_test_compare(ex->name, "packet from codecs", buf, len, packet, packet_len);

    memcpy(buf, packet, (size_t) packet_len);
    len = nfcp_frame_encode(buf, packet_len);
    status |= nfcp_test_compare(ex->name, "frame", buf, len, frame, frame_len);

    memcpy(buf, frame, (size_t) frame_len);
    len = nfcp_frame_decode(buf, frame_len);
    status |= nfcp_test_compare(ex->name, "unframed packet", buf, len, packet, packet_len);

    /* Byte 0 is class << 2 | call << 1 | resp */
    if (nfcp_pkt_hdr_info_unpack(&hdr, packet, packet_len) < 0 || hdr.cls != packet[0] >> 2
        || hdr.is_call != ((packet[0] >> 1) & 1) || hdr.is_resp != (packet[0] & 1) || hdr.op != packet[1]) {
        printf("[test error]: %s, header unpack mismatch\n", ex->name);
        status = -1;
    }
    return status;
}

/* Frames that the receiver drops */
static int nfcp_test_drop(
    void)
{
    static const char *const frames[] = {
        "7e",                                   /* Empty frame */
        "02 00 01 12 34 ab cd ec 7d 7e",        /* E1 cut by the abort sequence */
        "02 00 01 12 34 ab cd ec 7d 5c 7e",     /* E1 with a wrong CRC */
        "03 7e",                                /* Shorter than the CRC */
    };
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];
    int status = 0;
    size_t i;

    for (i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
        if (nfcp_frame_decode(buf, nfcp_test_hex(buf, frames[i])) >= 0) {
            printf("[test error]: Frame not dropped: %s\n", frames[i]);
            status = -1;
        }
    }
    return status;
}

/*
 * Stubs of the data sources and the transmission of the class STATE. nfcp_test_src holds what they return; the
 * last packet sent lands in nfcp_test_sent.
 */

struct sc_s {
    const char *name;
    sc_timing_t timing;
};

#define NFCP_TEST_SCHEDULES 2

static struct {
    identity_load_state_t load_state;
    const char *path;
    uint32_t line;
    const char *reason;
    uint8_t config_digest[32];
    uint8_t build_id[20];
    const char *commit;
    uint16_t schedule_count;
    sc_t schedules[NFCP_TEST_SCHEDULES];
    uint32_t heap_size;
    uint32_t heap_used;
    TickType_t tick;
    uint8_t chip_id_len;
} nfcp_test_src;

static uint8_t nfcp_test_sent[NFCP_PACKET_BUFFER_SIZE];
static int nfcp_test_sent_len;

identity_load_state_t identity_get_load_state(
    void)
{
    return nfcp_test_src.load_state;
}

/* Ignores the state, as a stop that happens after the read of the state would */
const char *identity_get_load_reason(
    void)
{
    return nfcp_test_src.reason;
}

const char *identity_get_load_path(
    uint32_t *line)
{
    if (nfcp_test_src.path != NULL) {
        *line = nfcp_test_src.line;
    }
    return nfcp_test_src.path;
}

const uint8_t *identity_get_config_digest(
    void)
{
    return (nfcp_test_src.load_state == IDENTITY_LOAD_RUNNING) ? NULL : nfcp_test_src.config_digest;
}

uint8_t identity_get_build_id(
    const uint8_t **id)
{
    *id = nfcp_test_src.build_id;
    return sizeof(nfcp_test_src.build_id);
}

const char *identity_get_commit(
    void)
{
    return nfcp_test_src.commit;
}

uint16_t sc_get_count(
    void)
{
    return nfcp_test_src.schedule_count;
}

sc_t *sc_get_by_index(
    uint16_t index)
{
    return (index < nfcp_test_src.schedule_count) ? &nfcp_test_src.schedules[index] : NULL;
}

const char *sc_get_name(
    const sc_t *sched)
{
    return sched->name;
}

void sc_get_timing(
    const sc_t *sched,
    sc_timing_t *timing)
{
    *timing = sched->timing;
}

uint32_t heap_get_size(
    void)
{
    return nfcp_test_src.heap_size;
}

uint32_t heap_get_usage(
    void)
{
    return nfcp_test_src.heap_used;
}

TickType_t xTaskGetTickCount(
    void)
{
    return nfcp_test_src.tick;
}

uint8_t platform_get_chip_id(
    const uint8_t **id)
{
    static const uint8_t chip_id[12] = {
        0x2e, 0x00, 0x39, 0x00, 0x0b, 0x51, 0x37, 0x31, 0x34, 0x34, 0x30, 0x36
    };
    *id = chip_id;
    return nfcp_test_src.chip_id_len;
}

int nfcp_tx_take(
    nfcp_t *nfcp)
{
    return 0;
}

void nfcp_tx_give(
    nfcp_t *nfcp)
{
}

int nfcp_tx_packet(
    nfcp_t *nfcp,
    uint8_t *buf,
    int len)
{
    memcpy(nfcp_test_sent, buf, (size_t) len);
    nfcp_test_sent_len = len;
    return 0;
}

/* The source of the examples E2, E15 and E17 */
static void nfcp_test_src_reset(
    void)
{
    int i;

    memset(&nfcp_test_src, 0, sizeof(nfcp_test_src));
    nfcp_test_src.load_state = IDENTITY_LOAD_STOP_CONFIG;
    nfcp_test_src.path = "/ext/nf/main.cfg";
    nfcp_test_src.line = 12;
    nfcp_test_src.reason = "Unknown type foo";
    nfcp_test_hex(nfcp_test_src.config_digest, NFCP_TEST_CONFIG_DIGEST);
    for (i = 0; i < 20; i++) {
        nfcp_test_src.build_id[i] = (uint8_t) (0x10 + i);
    }
    nfcp_test_src.commit = NFCP_TEST_COMMIT;
    nfcp_test_src.schedule_count = 1;
    nfcp_test_src.schedules[0] = (sc_t) {
        .name = "ctrl",
        .timing = {.runs = 4000, .period_last_us = 1000, .period_max_us = 1012, .exec_last_us = 37, .exec_max_us = 52}
    };
    nfcp_test_src.heap_size = 0x00010000;
    nfcp_test_src.heap_used = 0x1234;
    nfcp_test_src.tick = 0x89abcdef;
    nfcp_test_src.chip_id_len = 12;
}

/**
 * Runs the handler of a request packet, given as hex, and compares the packet it sends with the expected hex
 */
static int nfcp_test_handle(
    const char *name,
    const char *request,
    const char *expected)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    uint8_t exp[NFCP_PACKET_BUFFER_SIZE];
    int req_len = nfcp_test_hex(req, request);
    int exp_len = nfcp_test_hex(exp, expected);
    nfcp_pkt_hdr_call_t hdr;
    const nfcp_operation_t *op;
    nfcp_t nfcp;

    if (nfcp_pkt_hdr_call_unpack(&hdr, req, req_len) < 0 || hdr.cls != NFCP_CLS_STATE || !hdr.is_call
        || hdr.is_resp || hdr.op >= nfcp_cls_state.num_ops) {
        printf("[test error]: %s, invalid request\n", name);
        return -1;
    }
    op = &nfcp_cls_state.ops[hdr.op];
    nfcp_test_sent_len = -1;
    op->handler(&nfcp, NULL, true, hdr.seq_nr, &req[NFCP_PKT_HDR_CALL_LEN], req_len - NFCP_PKT_HDR_CALL_LEN);
    if (nfcp_test_sent_len > NFCP_MAX_PACKET_LENGTH) {
        printf("[test error]: %s, response of %d bytes\n", name, nfcp_test_sent_len);
        return -1;
    }
    return nfcp_test_compare(name, "response of handler", nfcp_test_sent, nfcp_test_sent_len, exp, exp_len);
}

/* 47 characters, the longest reason */
#define NFCP_TEST_REASON_47 "Reason of forty-seven characters, the longest.."

/* The handlers of STATE */
static int nfcp_test_state(
    void)
{
    static char path[201];
    static char name[201];
    char expected[4 * NFCP_MAX_PACKET_LENGTH];
    int status = 0;
    int i;

    /* The examples */
    nfcp_test_src_reset();
    status |= nfcp_test_handle("E14 to E15", nfcp_test_examples[13].packet, nfcp_test_examples[14].packet);
    status |= nfcp_test_handle("E16 to E17", nfcp_test_examples[15].packet, nfcp_test_examples[16].packet);

    /* GET_IDENTITY: the status byte, then the identity block of E2, from its offset 6 */
    nfcp_test_src.load_state = IDENTITY_LOAD_COMPLETE;
    snprintf(expected, sizeof(expected), "13 00 21 00 %s", nfcp_test_examples[1].packet + 3 * 6);
    status |= nfcp_test_handle("GET_IDENTITY", "12 00 21", expected);
    status |= nfcp_test_handle("GET_IDENTITY with payload", "12 00 22 00", "13 00 22 01");

    /* A dirty build, while loading: no digest */
    nfcp_test_src.commit = NFCP_TEST_COMMIT "-dirty";
    nfcp_test_src.load_state = IDENTITY_LOAD_RUNNING;
    i = snprintf(expected, sizeof(expected), "13 00 23 00 00 03 14 %.*s", 3 * 40 - 1,
        nfcp_test_examples[1].packet + 3 * 9);
    for (; i < 3 * (3 + 1 + NFCP_IDENTITY_LEN) - 1; i += 3) {
        memcpy(&expected[i], " 00", 4);
    }
    status |= nfcp_test_handle("GET_IDENTITY dirty, loading", "12 00 23", expected);
    /* A commit that is no hex: no commit */
    nfcp_test_src.commit = "unknown";
    nfcp_test_src.load_state = IDENTITY_LOAD_COMPLETE;
    snprintf(expected, sizeof(expected), "13 00 24 00 01 00 %s", nfcp_test_examples[1].packet + 3 * 8);
    memcpy(expected + 3 * 7 + 3 * 20, "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 ", 3 * 20);
    status |= nfcp_test_handle("GET_IDENTITY unknown commit", "12 00 24", expected);

    /* GET_LOAD in the other states */
    nfcp_test_src_reset();
    nfcp_test_src.load_state = IDENTITY_LOAD_RUNNING;
    status |= nfcp_test_handle("GET_LOAD running, stop meanwhile", "12 01 30", "13 01 30 00 00 00 00 00 00");
    nfcp_test_src.load_state = IDENTITY_LOAD_COMPLETE;
    nfcp_test_src.path = NULL;
    nfcp_test_src.reason = NULL;
    status |= nfcp_test_handle("GET_LOAD complete", "12 01 31", "13 01 31 00 01 00 00 00 00");
    nfcp_test_src.load_state = IDENTITY_LOAD_STOP_LINK;
    nfcp_test_src.reason = "No link x.y";
    status |= nfcp_test_handle("GET_LOAD stop at link", "12 01 32",
        "13 01 32 00 03 00 00 00 00 00 4e 6f 20 6c 69 6e 6b 20 78 2e 79");
    status |= nfcp_test_handle("GET_LOAD with payload", "12 01 33 00", "13 01 33 01");

    /* A path too long for the packet is cut at its end, so the reason fits */
    nfcp_test_src.load_state = IDENTITY_LOAD_STOP_CONFIG;
    memset(path, 'p', sizeof(path) - 1);
    nfcp_test_src.path = path;
    nfcp_test_src.line = 0x01020304;
    nfcp_test_src.reason = NFCP_TEST_REASON_47;
    i = snprintf(expected, sizeof(expected), "13 01 34 00 02 01 02 03 04");
    for (; i < 3 * (9 + 71) - 1; i += 3) {
        memcpy(&expected[i], " 70", 4);
    }
    i += snprintf(&expected[i], sizeof(expected) - (size_t) i, " 00");
    for (const char *c = NFCP_TEST_REASON_47; *c != '\0'; c++) {
        i += snprintf(&expected[i], sizeof(expected) - (size_t) i, " %02x", *c);
    }
    status |= nfcp_test_handle("GET_LOAD long path", "12 01 34", expected);

    /* GET_HEALTH */
    status |= nfcp_test_handle("GET_HEALTH", "12 02 40", "13 02 40 00 89 ab cd ef 00 01 00 00 00 00 12 34");
    status |= nfcp_test_handle("GET_HEALTH with payload", "12 02 41 01 02", "13 02 41 01");

    /* GET_SCHEDULE beyond the schedules, with none, malformed, and a name too long for the packet */
    nfcp_test_src_reset();
    status |= nfcp_test_handle("GET_SCHEDULE index 1 of 1", "12 03 50 00 01", "13 03 50 02");
    status |= nfcp_test_handle("GET_SCHEDULE index 256 of 1", "12 03 51 01 00", "13 03 51 02");
    status |= nfcp_test_handle("GET_SCHEDULE short", "12 03 52 00", "13 03 52 01");
    status |= nfcp_test_handle("GET_SCHEDULE long", "12 03 53 00 00 00", "13 03 53 01");
    nfcp_test_src.schedule_count = 2;
    memset(name, 'n', sizeof(name) - 1);
    nfcp_test_src.schedules[1] = (sc_t) {
        .name = name, .timing = {.runs = 1, .exec_last_us = 0xfffffffe, .exec_max_us = 0xffffffff}
    };
    i = snprintf(expected, sizeof(expected), "13 03 54 00 00 02 00 00 00 01 00 00 00 00 00 00 00 00 "
        "ff ff ff fe ff ff ff ff");
    for (; i < 3 * NFCP_MAX_PACKET_LENGTH - 1; i += 3) {
        memcpy(&expected[i], " 6e", 4);
    }
    status |= nfcp_test_handle("GET_SCHEDULE long name", "12 03 54 00 01", expected);
    nfcp_test_src.schedule_count = 0;
    status |= nfcp_test_handle("GET_SCHEDULE none", "12 03 55 00 00", "13 03 55 02");

    /* GET_CHIP_ID, of an STM32 and of the native target */
    status |= nfcp_test_handle("GET_CHIP_ID", "12 04 60",
        "13 04 60 00 2e 00 39 00 0b 51 37 31 34 34 30 36");
    nfcp_test_src.chip_id_len = 0;
    status |= nfcp_test_handle("GET_CHIP_ID empty", "12 04 61", "13 04 61 00");
    status |= nfcp_test_handle("GET_CHIP_ID with payload", "12 04 62 00", "13 04 62 01");
    return status;
}

int main(
    void)
{
    int status = 0;
    size_t i;

    /* The check value of CRC-16/XMODEM, section 4.1 */
    if (crc16((const uint8_t *) "123456789", 9, 0, CRC16_POLY_CCITT) != 0x31c3) {
        printf("[test error]: CRC check value mismatch\n");
        status = -1;
    }
    for (i = 0; i < sizeof(nfcp_test_examples) / sizeof(nfcp_test_examples[0]); i++) {
        status |= nfcp_test_run(&nfcp_test_examples[i]);
    }
    status |= nfcp_test_drop();
    status |= nfcp_test_state();
    return status != 0;
}
