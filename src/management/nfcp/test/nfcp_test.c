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
 * Checks the example packets of classes MGMT, CAP, MONITOR, FILE, STATE, PARAM and SIM in docs/nfcp-specification.md section 10 against
 * the packet codecs and the framing of the firmware: each packet is built with the codecs and compared, framed and
 * compared, and unframed again. The handlers of STATE run on the example requests and on further cases, on the real
 * identity, scheduler and heap of the build, and send through the real transmission of nfcp.c to a serial port that
 * keeps what it is given. The handlers of CAP for resources and peripherals run on the tables of the native chip.
 * The handlers of FILE run on two disks in RAM, formatted by f_mkfs(): `ext`, writable and exportable to the USB
 * host, as the SD card of the examples, and `int`, write-protected once it holds the boot.nfnet of E21, as the
 * internal disk. EXPORT hands `ext` over; the test stands in for the host, and gives it back with
 * disk_access_reclaim(). The stored reply is checked through nfcp_handle_packet(), as the task of an instance calls it.
 *
 * The tests run in a task of the RTOS, as the handlers do on a device: the mutexes of the scheduler and of the
 * transmission need a running scheduler. The schedules are never triggered, so their timing stays 0. The build ID
 * and the commit are those of the test program, so the expected identity takes them from core/identity.h;
 * nfcp_identity_commit() is checked on its own with fixed commits.
 */

#include "management/nfcp/test/test_nfcp.h"
#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_frame.h"
#include "management/nfcp/nfcp_cls_mgmt.h"
#include "management/nfcp/nfcp_cls_mgmt_pkt.h"
#include "management/nfcp/nfcp_cls_cap.h"
#include "management/nfcp/nfcp_cls_cap_pkt.h"
#include "management/nfcp/nfcp_cls_file.h"
#include "management/nfcp/nfcp_cls_file_pkt.h"
#include "management/nfcp/nfcp_cls_monitor.h"
#include "management/nfcp/nfcp_cls_monitor_pkt.h"
#include "management/nfcp/nfcp_monitor.h"
#include "management/nfcp/nfcp_cls_param.h"
#include "management/nfcp/nfcp_cls_param_pkt.h"
#include "management/nfcp/nfcp_cls_sim.h"
#include "management/nfcp/nfcp_cls_sim_pkt.h"
#include "management/nfcp/nfcp_cls_state.h"
#include "management/nfcp/nfcp_cls_state_pkt.h"
#include "management/nfcp/nfcp_identity.h"
#include "management/nfcp/nfcp_md.h"
#include "core/config.h"
#include "core/disk_access.h"
#include "core/file.h"
#include "core/identity.h"
#include "core/version.h"
#include "core/log.h"
#include "core/param.h"
#include "core/link.h"
#include "core/scheduler.h"
#include "core/test/test_interface.h"
#include "integration/heap.h"
#include "integration/rtos.h"
#include "lib/arming.h"
#include "lib/crc.h"
#include "lib/sha256.h"
#include "core/platform.h"
#include "model_time_sim.h"

#include "ff.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <setjmp.h>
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

/* Parameter digests of section 7.6: no parameters, and the example of kp, count and armed */
#define NFCP_TEST_PARAM_DIGEST_NONE "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
#define NFCP_TEST_PARAM_DIGEST_SPEC "e5e9f8ebae8be7563acab214e4591eb48e4381c646f8253764198a8274f3585b"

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
    return len + nfcp_cls_mgmt_pkt_session_id_req_pack(
                     &buf[len],
                     NFCP_CLS_MGMT_PKT_SESSION_ID_REQ_LEN,
                     &(const nfcp_cls_mgmt_pkt_session_id_req_t) {
                         .session_id = session_id,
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

    len += nfcp_cls_mgmt_pkt_session_info_pack(
        &buf[len],
        NFCP_CLS_MGMT_PKT_SESSION_INFO_LEN,
        &(const nfcp_cls_mgmt_pkt_session_info_t) {
            .version = NFCP_VERSION,
            .max_packet = NFCP_MAX_PACKET_LENGTH,
        });
    len += nfcp_pkt_identity_pack(
        &buf[len],
        NFCP_PKT_IDENTITY_LEN,
        &(const nfcp_pkt_identity_t) {
            .load_state = IDENTITY_LOAD_COMPLETE,
            .flags = NFCP_IDENTITY_FLAG_COMMIT | NFCP_IDENTITY_FLAG_PARAM_DIGEST,
            .build_id_len = 20,
            .version_major = 0,
            .version_minor = 1,
        });
    for (i = 0; i < 20; i++) {
        buf[len++] = (uint8_t) (0x10 + i);
    }
    len += nfcp_test_hex(&buf[len], NFCP_TEST_COMMIT);
    len += nfcp_test_hex(&buf[len], NFCP_TEST_CONFIG_DIGEST);
    len += nfcp_test_hex(&buf[len], NFCP_TEST_PARAM_DIGEST_NONE);
    return len;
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
    len += nfcp_cls_mgmt_pkt_log_message_pack(
        &buf[len],
        NFCP_CLS_MGMT_PKT_LOG_MESSAGE_LEN,
        &(const nfcp_cls_mgmt_pkt_log_message_t) {
            .context = 0,
            .text = "",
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
    return len + nfcp_pkt_hdr_call_pack(
                     &buf[len],
                     NFCP_PKT_HDR_CALL_LEN,
                     &(const nfcp_pkt_hdr_call_t) {
                         .cls = 63,
                         .is_call = 1,
                         .is_resp = 0,
                         .op = 0,
                         .seq_nr = 4,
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
    len += nfcp_cls_cap_pkt_info_resp_pack(
        &buf[len],
        NFCP_CLS_CAP_PKT_INFO_RESP_LEN,
        &(const nfcp_cls_cap_pkt_info_resp_t) {
            .rs_count = 162,
            .pp_count = 191,
            .md_count = 15,
            .cpu_mhz = 216,
            .target = "",
        });
    return len + nfcp_test_text(&buf[len], "nodeflight-stm32f722xe");
}

static int nfcp_test_obj_ref(
    uint8_t *buf,
    bool is_resp)
{
    int len = nfcp_set_header(buf, NFCP_CLS_CAP, NFCP_CLS_CAP_GET_MD, true, is_resp, 6);
    return len + nfcp_cls_cap_pkt_obj_ref_pack(
                     &buf[len],
                     NFCP_CLS_CAP_PKT_OBJ_REF_LEN,
                     &(const nfcp_cls_cap_pkt_obj_ref_t) {
                         .obj_id = 2,
                         .field_type = 1,
                         .field_idx = 0,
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
    len += nfcp_cls_cap_pkt_md_arg_pack(
        &buf[len],
        NFCP_CLS_CAP_PKT_MD_ARG_LEN,
        &(const nfcp_cls_cap_pkt_md_arg_t) {
            .mode = 0,
            .type = 0,
            .subtype = 2,
            .name = "",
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
    static const char text[] = "/ext/nf/main.nfnet\0Unknown type foo";
    return len + nfcp_cls_state_pkt_load_resp_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_state_pkt_load_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .state = IDENTITY_LOAD_STOP_CONFIG,
                         .stages = 1,
                         .line = 12,
                         .text = text,
                         .text_len = sizeof(text) - 1,
                     });
}

static int nfcp_test_e16(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_SCHEDULE, true, false, 8);
    return len + nfcp_cls_state_pkt_schedule_req_pack(
                     &buf[len],
                     NFCP_CLS_STATE_PKT_SCHEDULE_REQ_LEN,
                     &(const nfcp_cls_state_pkt_schedule_req_t) {
                         .index = 0,
                     });
}

static int nfcp_test_e17(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_SCHEDULE, true, true, 8);
    return len + nfcp_cls_state_pkt_schedule_resp_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_state_pkt_schedule_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .count = 1,
                         .runs = 4000,
                         .period_last_us = 1000,
                         .period_max_us = 1012,
                         .exec_last_us = 37,
                         .exec_max_us = 52,
                         .name = "ctrl",
                         .name_len = 4,
                     });
}

/* The file of E21 */
static const char nfcp_test_boot_cfg[] =
    "per ser_usb usb_vcp\nvar nfcp_lock bool false\nmod - nfcp ser_usb @nfcp_lock\n";
#define NFCP_TEST_BOOT_CFG_CRC32 0x92ff9233

/* The chunk of E22 */
static const char nfcp_test_chunk[] = "sch ctrl 1\n";
#define NFCP_TEST_CHUNK_CRC32 0xee903170

static int nfcp_test_open_req(
    uint8_t *buf,
    uint8_t seq_nr,
    uint8_t mode)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_OPEN, true, false, seq_nr);
    return len + nfcp_cls_file_pkt_open_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_file_pkt_open_req_t) {
                         .mode = mode,
                         .path = "/int/boot.nfnet",
                         .path_len = 15,
                     });
}

static int nfcp_test_file_status(
    uint8_t *buf,
    uint8_t op,
    uint8_t seq_nr,
    nfcp_status_t status)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, op, true, true, seq_nr);
    return len + nfcp_cls_file_pkt_status_pack(
                     &buf[len],
                     NFCP_CLS_FILE_PKT_STATUS_LEN,
                     &(const nfcp_cls_file_pkt_status_t) {
                         .status = status,
                     });
}

static int nfcp_test_e18(
    uint8_t *buf)
{
    return nfcp_test_open_req(buf, 9, NFCP_CLS_FILE_MODE_READ);
}

static int nfcp_test_e19(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_OPEN, true, true, 9);
    return len + nfcp_cls_file_pkt_open_resp_pack(
                     &buf[len],
                     NFCP_CLS_FILE_PKT_OPEN_RESP_LEN,
                     &(const nfcp_cls_file_pkt_open_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .size = sizeof(nfcp_test_boot_cfg) - 1,
                     });
}

static int nfcp_test_e20(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_READ, true, false, 10);
    return len + nfcp_cls_file_pkt_read_req_pack(
                     &buf[len],
                     NFCP_CLS_FILE_PKT_READ_REQ_LEN,
                     &(const nfcp_cls_file_pkt_read_req_t) {
                         .offset = 0,
                         .length = 112,
                     });
}

static int nfcp_test_e21(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_READ, true, true, 10);
    return len + nfcp_cls_file_pkt_read_resp_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_file_pkt_read_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .crc32 = NFCP_TEST_BOOT_CFG_CRC32,
                         .data = (const uint8_t *) nfcp_test_boot_cfg,
                         .data_len = sizeof(nfcp_test_boot_cfg) - 1,
                     });
}

static int nfcp_test_e22(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_WRITE, true, false, 11);
    return len + nfcp_cls_file_pkt_write_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_file_pkt_write_req_t) {
                         .offset = 0,
                         .crc32 = NFCP_TEST_CHUNK_CRC32,
                         .data = (const uint8_t *) nfcp_test_chunk,
                         .data_len = sizeof(nfcp_test_chunk) - 1,
                     });
}

static int nfcp_test_e23(
    uint8_t *buf)
{
    return nfcp_test_file_status(buf, NFCP_CLS_FILE_OP_WRITE, 11, NFCP_STATUS_OK);
}

static int nfcp_test_e24(
    uint8_t *buf)
{
    static const char paths[] = "/ext/nf/main.tmp\0/ext/nf/main.nfnet";
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_RENAME, true, false, 12);
    return len + nfcp_cls_file_pkt_rename_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_file_pkt_rename_req_t) {
                         .flags = NFCP_CLS_FILE_RENAME_REPLACE,
                         .paths = paths,
                         .paths_len = sizeof(paths) - 1,
                     });
}

static int nfcp_test_e25(
    uint8_t *buf)
{
    return nfcp_test_open_req(buf, 13, NFCP_CLS_FILE_MODE_WRITE);
}

static int nfcp_test_e26(
    uint8_t *buf)
{
    return nfcp_test_file_status(buf, NFCP_CLS_FILE_OP_OPEN, 13, NFCP_STATUS_READ_ONLY);
}

static int nfcp_test_e31(
    uint8_t *buf)
{
    return nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_RESET, true, false, 16);
}

static int nfcp_test_reset_resp(
    uint8_t *buf,
    uint8_t result)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_RESET, true, true, 16);
    return len + nfcp_cls_mgmt_pkt_reset_resp_pack(
                     &buf[len],
                     NFCP_CLS_MGMT_PKT_RESET_RESP_LEN,
                     &(const nfcp_cls_mgmt_pkt_reset_resp_t) {
                         .result = result,
                     });
}

static int nfcp_test_e32(
    uint8_t *buf)
{
    return nfcp_test_reset_resp(buf, NFCP_CLS_MGMT_RESET_RESTART);
}

static int nfcp_test_e33(
    uint8_t *buf)
{
    return nfcp_test_reset_resp(buf, NFCP_CLS_MGMT_RESET_NO_SESSION);
}

static int nfcp_test_e34(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_CHECKSUM, true, false, 17);
    return len + nfcp_cls_file_pkt_checksum_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_file_pkt_checksum_req_t) {
                         .offset = 0,
                         .length = NFCP_CLS_FILE_CHECKSUM_MAX,
                         .path = "/int/boot.nfnet",
                         .path_len = 15,
                     });
}

static int nfcp_test_e35(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_CHECKSUM, true, true, 17);
    return len + nfcp_cls_file_pkt_checksum_resp_pack(
                     &buf[len],
                     NFCP_CLS_FILE_PKT_CHECKSUM_RESP_LEN,
                     &(const nfcp_cls_file_pkt_checksum_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .covered = sizeof(nfcp_test_boot_cfg) - 1,
                         .crc32 = NFCP_TEST_BOOT_CFG_CRC32,
                     });
}

static int nfcp_test_e36(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_EXPORT, true, false, 18);
    return len + nfcp_cls_file_pkt_export_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_file_pkt_export_req_t) {
                         .name = "ext",
                         .name_len = 3,
                     });
}

static int nfcp_test_e37(
    uint8_t *buf)
{
    return nfcp_test_file_status(buf, NFCP_CLS_FILE_OP_EXPORT, 18, NFCP_STATUS_OK);
}

static int nfcp_test_set_req(
    uint8_t *buf,
    uint8_t seq_nr,
    uint8_t type,
    uint32_t value,
    const char *name)
{
    int len = nfcp_set_header(buf, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, true, false, seq_nr);
    return len + nfcp_cls_param_pkt_set_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_param_pkt_set_req_t) {
                         .type = type,
                         .value = value,
                         .name = name,
                         .name_len = (uint16_t) strlen(name),
                     });
}

static int nfcp_test_e27(
    uint8_t *buf)
{
    return nfcp_test_set_req(buf, 14, LK_TYPE_FLOAT, 0x3fc00000, "kp");
}

static int nfcp_test_e28(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, true, true, 14);
    return len + nfcp_cls_param_pkt_value_resp_pack(
                     &buf[len],
                     NFCP_CLS_PARAM_PKT_VALUE_RESP_LEN,
                     &(const nfcp_cls_param_pkt_value_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .type = LK_TYPE_FLOAT,
                         .value = 0x3fc00000,
                     });
}

static int nfcp_test_e29(
    uint8_t *buf)
{
    return nfcp_test_set_req(buf, 15, LK_TYPE_INT, (uint32_t) -7, "count");
}

static int nfcp_test_e30(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, true, true, 15);
    return len + nfcp_cls_param_pkt_status_pack(
                     &buf[len],
                     NFCP_CLS_PARAM_PKT_STATUS_LEN,
                     &(const nfcp_cls_param_pkt_status_t) {
                         .status = NFCP_STATUS_RANGE,
                     });
}

static int nfcp_test_e38(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_LIST, true, false, 19);
    return len + nfcp_cls_monitor_pkt_index_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_index_req_t) {
                         .index = 0,
                     });
}

static int nfcp_test_e39(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_LIST, true, true, 19);
    return len + nfcp_cls_monitor_pkt_list_resp_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_list_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .count = 2,
                         .channels = 16,
                         .buffer = 8192,
                         .state = NFCP_MONITOR_FREE,
                         .name = "mon_fast",
                         .name_len = 8,
                     });
}

static int nfcp_test_e40(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_OPEN, true, false, 20);
    return len + nfcp_cls_monitor_pkt_open_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_open_req_t) {
                         .index = 0,
                         .decimation = 2,
                         .schedule = "fast",
                         .schedule_len = 4,
                     });
}

static int nfcp_test_e41(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_OPEN, true, true, 20);
    return len + nfcp_cls_monitor_pkt_open_resp_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_open_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .period = 0.000125f,
                     });
}

static int nfcp_test_e42(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_SET_CHANNEL, true, false, 21);
    return len + nfcp_cls_monitor_pkt_channel_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_channel_req_t) {
                         .index = 0,
                         .channel = 0,
                         .output = "gyro.gyro_x",
                         .output_len = 11,
                     });
}

static int nfcp_test_e43(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_SET_CHANNEL, true, true, 21);
    return len + nfcp_cls_monitor_pkt_channel_resp_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_channel_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .type = LK_TYPE_FLOAT,
                     });
}

static int nfcp_test_e44(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_START, true, false, 23);
    return len + nfcp_cls_monitor_pkt_start_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_start_req_t) {
                         .index = 0,
                         .channels = 2,
                     });
}

static int nfcp_test_e45(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_START, true, true, 23);
    return len + nfcp_cls_monitor_pkt_status_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_status_t) {
                         .status = NFCP_STATUS_OK,
                     });
}

static int nfcp_test_e46(
    uint8_t *buf)
{
    /* Per sample the time, a float and a bool: 1.5 and true, -0.5 and false */
    static const uint8_t samples[] = {0x00, 0x00, 0x00, 0xfa, 0x3f, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
                                      0x00, 0x00, 0x00, 0xfb, 0xbf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_FRAME, false, false, 0);
    return len + nfcp_cls_monitor_pkt_frame_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_frame_t) {
                         .index = 0,
                         .number = 1000,
                         .samples = samples,
                         .samples_len = sizeof(samples),
                     });
}

static int nfcp_test_e47(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_STOP, true, false, 24);
    return len + nfcp_cls_monitor_pkt_index_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_index_req_t) {
                         .index = 0,
                     });
}

static int nfcp_test_e48(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_STOP, true, true, 24);
    return len + nfcp_cls_monitor_pkt_status_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_status_t) {
                         .status = NFCP_STATUS_OK,
                     });
}

static int nfcp_test_e49(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_SET_INPUT, true, false, 25);
    return len + nfcp_cls_sim_pkt_input_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_input_req_t) {
                         .value = 1.0f,
                         .name = "setpoint",
                         .name_len = 8,
                     });
}

static int nfcp_test_e50(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_SET_INPUT, true, true, 25);
    return len + nfcp_cls_sim_pkt_status_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_status_t) {
                         .status = NFCP_STATUS_OK,
                     });
}

static int nfcp_test_e60(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_SET_INPUT_BOOL, true, false, 29);
    return len + nfcp_cls_sim_pkt_input_bool_req_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_input_bool_req_t) {
                         .value = 1,
                         .name = "arm",
                         .name_len = 3,
                     });
}

static int nfcp_test_e61(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_SET_INPUT_BOOL, true, true, 29);
    return len + nfcp_cls_sim_pkt_status_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_status_t) {
                         .status = NFCP_STATUS_OK,
                     });
}

static int nfcp_test_e51(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_RUN_UNTIL, true, false, 26);
    return len + nfcp_cls_sim_pkt_time_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_time_t) {
                         .time = 2500000,
                     });
}

static int nfcp_test_e52(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_RUN_UNTIL, true, true, 26);
    return len + nfcp_cls_sim_pkt_status_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_status_t) {
                         .status = NFCP_STATUS_OK,
                     });
}

static int nfcp_test_e53(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_REACHED, false, false, 0);
    return len + nfcp_cls_sim_pkt_time_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_time_t) {
                         .time = 2500000,
                     });
}

static int nfcp_test_e54(
    uint8_t *buf)
{
    return nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_GET_STATE, true, false, 27);
}

static int nfcp_test_e55(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_GET_STATE, true, true, 27);
    return len + nfcp_cls_sim_pkt_state_resp_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_sim_pkt_state_resp_t) {
                         .status = NFCP_STATUS_OK,
                         .time = 2500000,
                         .running = 0,
                     });
}

static int nfcp_test_e56(
    uint8_t *buf)
{
    return nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_BOOTLOADER, true, false, 28);
}

static int nfcp_test_bootloader_resp(
    uint8_t *buf,
    uint8_t result)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_BOOTLOADER, true, true, 28);
    return len + nfcp_cls_mgmt_pkt_reset_resp_pack(
                     &buf[len],
                     NFCP_CLS_MGMT_PKT_RESET_RESP_LEN,
                     &(const nfcp_cls_mgmt_pkt_reset_resp_t) {
                         .result = result,
                     });
}

static int nfcp_test_e57(
    uint8_t *buf)
{
    return nfcp_test_bootloader_resp(buf, NFCP_CLS_MGMT_RESET_RESTART);
}

static int nfcp_test_e58(
    uint8_t *buf)
{
    return nfcp_test_bootloader_resp(buf, NFCP_CLS_MGMT_RESET_UNSUPPORTED);
}

static int nfcp_test_e59(
    uint8_t *buf)
{
    int len = nfcp_set_header(buf, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_INVALID_OPERATION, false, false, 0);
    return len + nfcp_test_e56(&buf[len]);
}

static const nfcp_test_example_t nfcp_test_examples[] = {
    {"E1", "02 00 01 12 34 ab cd", "02 00 01 12 34 ab cd 1d b3 7e", nfcp_test_e1},
    {"E2",
     "03 00 01 01 00 80 01 05 14 00 01 10 11 12 13 14\n"
     "15 16 17 18 19 1a 1b 1c 1d 1e 1f 20 21 22 23 e9\n"
     "b8 b8 85 3e 57 8b bf 59 37 cb 75 c4 83 d0 57 89\n"
     "c3 15 a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab c1 9e\n"
     "3a be 1b f9 94 36 1b f2 de a0 45 f8 af 24 c9 cd\n"
     "62 1a 0f e3 b0 c4 42 98 fc 1c 14 9a fb f4 c8 99\n"
     "6f b9 24 27 ae 41 e4 64 9b 93 4c a4 95 99 1b 78\n"
     "52 b8 55",
     "03 00 01 01 00 80 01 05 14 00 01 10 11 12 13 14\n"
     "15 16 7d 37 18 7d 39 1a 1b 1c 1d 1e 1f 20 21 22\n"
     "23 e9 b8 b8 85 3e 57 8b bf 59 37 cb 75 c4 83 d0\n"
     "57 89 c3 15 a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab\n"
     "c1 9e 3a be 1b f9 94 36 1b f2 de a0 45 f8 af 24\n"
     "c9 cd 62 1a 0f e3 b0 c4 42 98 fc 1c 14 9a fb f4\n"
     "c8 99 6f b9 24 27 ae 41 e4 64 9b 93 4c a4 95 99\n"
     "1b 78 52 b8 55 38 f3 7e",
     nfcp_test_e2},
    {"E3", "02 00 02 12 34 ab cd", "02 00 02 12 34 ab cd f3 61 7e", nfcp_test_e3},
    {"E4", "03 00 02", "03 00 02 b5 8e 7e", nfcp_test_e4},
    {"E5", "02 00 03 00 00 00 00", "02 00 03 00 00 00 00 7f ff 7e", nfcp_test_e5},
    {"E6", "03 00 03", "03 00 03 a5 af 7e", nfcp_test_e6},
    {"E7",
     "00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f\n"
     "6d 70 6c 65 74 65",
     "00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f\n"
     "6d 70 6c 65 74 65 3b 05 7e",
     nfcp_test_e7},
    {"E8", "fe 00 04", "fe 00 04 74 4b 7e", nfcp_test_e8},
    {"E9", "00 02 fe 00 04", "00 02 fe 00 04 44 b3 7e", nfcp_test_e9},
    {"E10", "06 00 05", "06 00 05 2e 99 7e", nfcp_test_e10},
    {"E11",
     "07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66\n"
     "6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78\n"
     "65",
     "07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66\n"
     "6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78\n"
     "65 f9 9b 7e",
     nfcp_test_e11},
    {"E12", "06 03 06 00 02 01 00 00", "06 03 06 00 02 01 00 00 3e ce 7e", nfcp_test_e12},
    {"E13",
     "07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61\n"
     "6c",
     "07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61\n"
     "6c ec 15 7e",
     nfcp_test_e13},
    {"E14", "12 01 07", "12 01 07 a2 49 7e", nfcp_test_e14},
    {"E15",
     "13 01 07 00 02 00 01 00 00 00 0c 2f 65 78 74 2f\n"
     "6e 66 2f 6d 61 69 6e 2e 6e 66 6e 65 74 00 55 6e\n"
     "6b 6e 6f 77 6e 20 74 79 70 65 20 66 6f 6f",
     "13 01 07 00 02 00 01 00 00 00 0c 2f 65 78 74 2f\n"
     "6e 66 2f 6d 61 69 6e 2e 6e 66 6e 65 74 00 55 6e\n"
     "6b 6e 6f 77 6e 20 74 79 70 65 20 66 6f 6f 6a 0c\n"
     "7e",
     nfcp_test_e15},
    {"E16", "12 03 08 00 00", "12 03 08 00 00 63 a8 7e", nfcp_test_e16},
    {"E17",
     "13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00\n"
     "03 f4 00 00 00 25 00 00 00 34 63 74 72 6c",
     "13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00\n"
     "03 f4 00 00 00 25 00 00 00 34 63 74 72 6c 9b b6\n"
     "7e",
     nfcp_test_e17},
    {"E18",
     "0a 02 09 00 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66\n"
     "6e 65 74",
     "0a 02 09 00 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66\n"
     "6e 65 74 e4 ea 7e",
     nfcp_test_e18},
    {"E19", "0b 02 09 00 00 00 00 4b", "0b 02 09 00 00 00 00 4b 36 3f 7e", nfcp_test_e19},
    {"E20", "0a 03 0a 00 00 00 00 00 70", "0a 03 0a 00 00 00 00 00 70 b2 46 7e", nfcp_test_e20},
    {"E21",
     "0b 03 0a 00 92 ff 92 33 70 65 72 20 73 65 72 5f\n"
     "75 73 62 20 75 73 62 5f 76 63 70 0a 76 61 72 20\n"
     "6e 66 63 70 5f 6c 6f 63 6b 20 62 6f 6f 6c 20 66\n"
     "61 6c 73 65 0a 6d 6f 64 20 2d 20 6e 66 63 70 20\n"
     "73 65 72 5f 75 73 62 20 40 6e 66 63 70 5f 6c 6f\n"
     "63 6b 0a",
     "0b 03 0a 00 92 ff 92 33 70 65 72 20 73 65 72 5f\n"
     "75 73 62 20 75 73 62 5f 76 63 70 0a 76 61 72 20\n"
     "6e 66 63 70 5f 6c 6f 63 6b 20 62 6f 6f 6c 20 66\n"
     "61 6c 73 65 0a 6d 6f 64 20 2d 20 6e 66 63 70 20\n"
     "73 65 72 5f 75 73 62 20 40 6e 66 63 70 5f 6c 6f\n"
     "63 6b 0a 1e 88 7e",
     nfcp_test_e21},
    {"E22",
     "0a 04 0b 00 00 00 00 ee 90 31 70 73 63 68 20 63\n"
     "74 72 6c 20 31 0a",
     "0a 04 0b 00 00 00 00 ee 90 31 70 73 63 68 20 63\n"
     "74 72 6c 20 31 0a 02 bd 7e",
     nfcp_test_e22},
    {"E23", "0b 04 0b 00", "0b 04 0b 00 9a e5 7e", nfcp_test_e23},
    {"E24",
     "0a 06 0c 01 2f 65 78 74 2f 6e 66 2f 6d 61 69 6e\n"
     "2e 74 6d 70 00 2f 65 78 74 2f 6e 66 2f 6d 61 69\n"
     "6e 2e 6e 66 6e 65 74",
     "0a 06 0c 01 2f 65 78 74 2f 6e 66 2f 6d 61 69 6e\n"
     "2e 74 6d 70 00 2f 65 78 74 2f 6e 66 2f 6d 61 69\n"
     "6e 2e 6e 66 6e 65 74 39 3d 7e",
     nfcp_test_e24},
    {"E25",
     "0a 02 0d 01 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66\n"
     "6e 65 74",
     "0a 02 0d 01 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66\n"
     "6e 65 74 0f 46 7e",
     nfcp_test_e25},
    {"E26", "0b 02 0d 04", "0b 02 0d 04 c2 67 7e", nfcp_test_e26},
    {"E27", "16 03 0e 01 3f c0 00 00 6b 70", "16 03 0e 01 3f c0 00 00 6b 70 7d 5d 54 7e", nfcp_test_e27},
    {"E28", "17 03 0e 00 01 3f c0 00 00", "7d 37 03 0e 00 01 3f c0 00 00 74 7b 7e", nfcp_test_e28},
    {"E29", "16 03 0f 03 ff ff ff f9 63 6f 75 6e 74", "16 03 0f 03 ff ff ff f9 63 6f 75 6e 74 b5 11 7e", nfcp_test_e29},
    {"E30", "17 03 0f 08", "7d 37 03 0f 08 06 2c 7e", nfcp_test_e30},
    {"E31", "02 04 10", "02 04 10 7c 09 7e", nfcp_test_e31},
    {"E32", "03 04 10 00", "03 04 10 00 c0 af 7e", nfcp_test_e32},
    {"E33", "03 04 10 01", "03 04 10 01 d0 8e 7e", nfcp_test_e33},
    {"E34",
     "0a 09 11 00 00 00 00 00 01 00 00 2f 69 6e 74 2f\n"
     "62 6f 6f 74 2e 6e 66 6e 65 74",
     "0a 09 11 00 00 00 00 00 01 00 00 2f 69 6e 74 2f\n"
     "62 6f 6f 74 2e 6e 66 6e 65 74 88 2c 7e",
     nfcp_test_e34},
    {"E35", "0b 09 11 00 00 00 00 4b 92 ff 92 33", "0b 09 11 00 00 00 00 4b 92 ff 92 33 7a 60 7e", nfcp_test_e35},
    {"E36", "0a 0a 12 65 78 74", "0a 0a 12 65 78 74 f7 0b 7e", nfcp_test_e36},
    {"E37", "0b 0a 12 00", "0b 0a 12 00 38 0f 7e", nfcp_test_e37},
    {"E38", "0e 00 13 00", "0e 00 13 00 70 ba 7e", nfcp_test_e38},
    {"E39",
     "0f 00 13 00 02 10 00 00 20 00 00 6d 6f 6e 5f 66\n"
     "61 73 74",
     "0f 00 13 00 02 10 00 00 20 00 00 6d 6f 6e 5f 66\n"
     "61 73 74 eb 65 7e",
     nfcp_test_e39},
    {"E40", "0e 01 14 00 00 02 66 61 73 74", "0e 01 14 00 00 02 66 61 73 74 f4 bd 7e", nfcp_test_e40},
    {"E41", "0f 01 14 00 39 03 12 6f", "0f 01 14 00 39 03 12 6f 32 2e 7e", nfcp_test_e41},
    {"E42",
     "0e 02 15 00 00 67 79 72 6f 2e 67 79 72 6f 5f 78",
     "0e 02 15 00 00 67 79 72 6f 2e 67 79 72 6f 5f 78\n"
     "35 01 7e",
     nfcp_test_e42},
    {"E43", "0f 02 15 00 01", "0f 02 15 00 01 21 2f 7e", nfcp_test_e43},
    {"E44", "0e 03 17 00 02", "0e 03 7d 37 00 02 a3 c9 7e", nfcp_test_e44},
    {"E45", "0f 03 17 00", "0f 03 7d 37 00 93 9a 7e", nfcp_test_e45},
    {"E46",
     "0c 05 00 00 00 03 e8 00 00 00 fa 3f c0 00 00 00\n"
     "00 00 01 00 00 00 fb bf 00 00 00 00 00 00 00",
     "0c 05 00 00 00 03 e8 00 00 00 fa 3f c0 00 00 00\n"
     "00 00 01 00 00 00 fb bf 00 00 00 00 00 00 00 9d\n"
     "28 7e",
     nfcp_test_e46},
    {"E47", "0e 04 18 00", "0e 04 18 00 70 80 7e", nfcp_test_e47},
    {"E48", "0f 04 18 00", "0f 04 18 00 06 34 7e", nfcp_test_e48},
    {"E49",
     "1a 02 19 3f 80 00 00 73 65 74 70 6f 69 6e 74",
     "1a 02 7d 39 3f 80 00 00 73 65 74 70 6f 69 6e 74\n"
     "75 ac 7e",
     nfcp_test_e49},
    {"E50", "1b 02 19 00", "1b 02 7d 39 00 56 f3 7e", nfcp_test_e50},
    {"E51", "1a 01 1a 00 00 00 00 00 26 25 a0", "1a 01 1a 00 00 00 00 00 26 25 a0 28 b3 7e", nfcp_test_e51},
    {"E52", "1b 01 1a 00", "1b 01 1a 00 5a f0 7e", nfcp_test_e52},
    {"E53", "18 03 00 00 00 00 00 26 25 a0", "18 03 00 00 00 00 00 26 25 a0 6a 3f 7e", nfcp_test_e53},
    {"E54", "1a 00 1b", "1a 00 1b eb 64 7e", nfcp_test_e54},
    {"E55", "1b 00 1b 00 00 00 00 00 00 26 25 a0 00", "1b 00 1b 00 00 00 00 00 00 26 25 a0 00 15 91 7e", nfcp_test_e55},
    {"E56", "02 05 1c", "02 05 1c 8e b4 7e", nfcp_test_e56},
    {"E57", "03 05 1c 00", "03 05 1c 00 b2 f2 7e", nfcp_test_e57},
    {"E58", "03 05 1c 03", "03 05 1c 03 82 91 7e", nfcp_test_e58},
    {"E59", "00 03 02 05 1c", "00 03 02 05 1c c8 f8 7e", nfcp_test_e59},
    {"E60", "1a 04 1d 00 00 00 01 61 72 6d", "1a 04 1d 00 00 00 01 61 72 6d 1f 8e 7e", nfcp_test_e60},
    {"E61", "1b 04 1d 00", "1b 04 1d 00 28 97 7e", nfcp_test_e61},
};

/**
 * Returns the example of name, as "E18"
 */
static const nfcp_test_example_t *nfcp_test_example(
    const char *name)
{
    size_t i;

    for (i = 0; i < sizeof(nfcp_test_examples) / sizeof(nfcp_test_examples[0]); i++) {
        if (strcmp(nfcp_test_examples[i].name, name) == 0) {
            return &nfcp_test_examples[i];
        }
    }
    return NULL;
}

/* @verifies nffwlib-std-1@1 */
TEST nfcp_test_crc_check_value(
    void)
{
    /* The check value of CRC-16/IBM-3740, section 4.1 */
    ASSERT_EQ_FMT(0x29b1, crc16((const uint8_t *) "123456789", 9, 0xffff, CRC16_POLY_CCITT), "0x%04x");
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

/* @verifies nffwlib-std-1@1 */
TEST nfcp_test_example_frame(
    const nfcp_test_example_t *ex)
{
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];
    int len = nfcp_frame_encode(buf, nfcp_test_hex(buf, ex->packet));

    CHECK_CALL(nfcp_test_compare(ex->frame, buf, len));
    PASS();
}

/* @verifies nffwlib-std-1@1 */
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
    {"abort", "02 00 01 12 34 ab cd 1d 7d 7e"},                 /* E1 cut by the abort sequence */
    {"crc", "02 00 01 12 34 ab cd 1d b2 7e"},                   /* E1 with a wrong CRC */
    {"start_0", "02 00 01 12 34 ab cd ec 7d 5d 7e"},            /* E1 with the CRC of the initial value 0 */
    {"short", "03 7e"},                                         /* Shorter than the CRC */
    {"merged", "02 00 01 12 34 ab cd 1d b3 03 00 02 b5 8e 7e"}, /* E1 without its boundary, then E4 */
    {"zeros", "00 00 02 00 01 12 34 ab cd 1d b3 7e"},           /* E1 after a break of the line */
};

/* @verifies nffwmgt-nfcp-2@1 */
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

/*
 * RESET and BOOTLOADER drain the transmitter, then restart the device. While nfcp_test_reset_armed, the drain jumps
 * back to the test instead. The restart in the boot loader jumps back too, to tell the two restarts apart.
 */
static jmp_buf nfcp_test_reset_jmp;
static bool nfcp_test_reset_armed;
static int nfcp_test_drains;

/* In place of those of the platform */
static bool nfcp_test_has_bootloader;

bool platform_has_bootloader(
    void)
{
    return nfcp_test_has_bootloader;
}

platform_reset_cause_t platform_get_reset_cause(
    void)
{
    return PLATFORM_RESET_BROWN_OUT;
}

void platform_reset_bootloader(
    void)
{
    longjmp(nfcp_test_reset_jmp, 1);
}

static void nfcp_test_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    nfcp_test_drains++;
    if (nfcp_test_reset_armed) {
        nfcp_test_reset_armed = false;
        longjmp(nfcp_test_reset_jmp, 1);
    }
}

static if_serial_t nfcp_test_serial = {
    .tx_write = nfcp_test_tx_write,
    .tx_wait_done = nfcp_test_tx_wait_done,
};

/* The prohibit-write input, false unless a test of it sets it */
static bool nfcp_test_prohibit_write;

static nfcp_t nfcp_test_nfcp = {
    .prohibit_write = &nfcp_test_prohibit_write,
};

/* The NFCP of another link, with a session and an open file of its own */
static nfcp_t nfcp_test_nfcp_other = {
    .prohibit_write = &nfcp_test_prohibit_write,
};

/* Takes the requests of the tests */
static nfcp_t *nfcp_test_link = &nfcp_test_nfcp;

/**
 * Returns the class of the handlers under test of number cls, or NULL
 */
static const nfcp_cls_t *nfcp_test_class(
    uint8_t cls)
{
    switch (cls) {
    case NFCP_CLS_MGMT:
        return &nfcp_cls_mgmt;
    case NFCP_CLS_CAP:
        return &nfcp_cls_cap;
    case NFCP_CLS_FILE:
        return &nfcp_cls_file;
    case NFCP_CLS_STATE:
        return &nfcp_cls_state;
    case NFCP_CLS_PARAM:
        return &nfcp_cls_param;
    default:
        return NULL;
    }
}

/**
 * Runs the handler of a request packet, with the storage of its class in nfcp_test_link, and leaves what it sends,
 * framed, in nfcp_test_sent
 */
static enum greatest_test_res nfcp_test_call(
    const uint8_t *request,
    int request_len)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    nfcp_pkt_hdr_call_t hdr;
    const nfcp_cls_t *cls;

    memcpy(req, request, (size_t) request_len);
    ASSERT_GTE(nfcp_pkt_hdr_call_unpack(&hdr, req, request_len), 0);
    cls = nfcp_test_class(hdr.cls);
    ASSERT(cls != NULL);
    ASSERT(hdr.is_call && !hdr.is_resp);
    ASSERT_GT(cls->num_ops, hdr.op);

    nfcp_test_sent_len = 0;
    ASSERT_EQ(
        NFCP_OP_STATUS_SUCCESS,
        cls->ops[hdr.op].handler(
            nfcp_test_link,
            nfcp_test_link->class_storage[hdr.cls],
            true,
            hdr.seq_nr,
            &req[NFCP_PKT_HDR_CALL_LEN],
            request_len - NFCP_PKT_HDR_CALL_LEN));
    PASS();
}

/**
 * Runs the handler of a request packet, and unframes the packet it sends into sent
 */
static enum greatest_test_res nfcp_test_run(
    const uint8_t *request,
    int request_len,
    uint8_t *sent,
    int *sent_len)
{
    CHECK_CALL(nfcp_test_call(request, request_len));

    memcpy(sent, nfcp_test_sent, (size_t) nfcp_test_sent_len);
    *sent_len = nfcp_frame_decode(sent, nfcp_test_sent_len);
    ASSERTm("Invalid frame of response", *sent_len >= 0);
    ASSERT_GTE(NFCP_MAX_PACKET_LENGTH, *sent_len);
    PASS();
}

/**
 * Runs the handler of a request packet, and compares the packet it sends with the expected one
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

/* The stop of E15, after one started stage */
static void nfcp_test_load_stop_e15(
    void)
{
    nfcp_test_load();
    identity_stage_started();
    identity_load_stop_config("/ext/nf/main.nfnet", 12, "Unknown type foo", NULL);
}

/* The identity block of E2 from its offset 6, with the build ID and the commit of the test program */
#define NFCP_TEST_E2_IDENTITY 6

/**
 * Writes the response to GET_IDENTITY with sequence number seq_nr: in load state 1 as in E2, with the parameter digest
 * of the hex digits param_digest and flag bit 2; or, for param_digest NULL, in state 0 without either digest
 *
 * @return the length of the packet
 */
static int nfcp_test_identity(
    uint8_t *dst,
    uint8_t seq_nr,
    const char *param_digest)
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

    /* Build ID: at offset 5, its length at 2; the version at 3 and 4 */
    block[2] = build_id_len;
    block[3] = VERSION_MAJOR;
    block[4] = VERSION_MINOR;
    memcpy(&block[5], build_id, build_id_len);

    /* Commit: at offset 25; flag bit 0 for 40 hex digits, bit 1 with -dirty after them */
    memset(&block[25], 0, NFCP_IDENTITY_COMMIT_SIZE);
    block[1] = 0;
    if (digits == 2 * NFCP_IDENTITY_COMMIT_SIZE && (commit[digits] == '\0' || strcmp(&commit[digits], "-dirty") == 0)) {
        memcpy(commit_hex, commit, digits);
        commit_hex[digits] = '\0';
        nfcp_test_hex(&block[25], commit_hex);
        block[1] = (commit[digits] == '\0') ? NFCP_IDENTITY_FLAG_COMMIT
                                            : NFCP_IDENTITY_FLAG_COMMIT | NFCP_IDENTITY_FLAG_DIRTY;
    }

    /* Config digest: at offset 45, parameter digest at offset 77 */
    if (param_digest == NULL) {
        block[0] = IDENTITY_LOAD_RUNNING;
        memset(&block[45], 0, 2 * NFCP_IDENTITY_DIGEST_SIZE);
    } else {
        block[1] |= NFCP_IDENTITY_FLAG_PARAM_DIGEST;
        nfcp_test_hex(&block[77], param_digest);
    }
    return NFCP_PKT_HDR_CALL_LEN + 1 + NFCP_IDENTITY_LEN;
}

/* @verifies nffwmgt-ctl-5@1 */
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
    CHECK_CALL(
        nfcp_test_handle(req, sizeof(req), expected, nfcp_test_identity(expected, 0x21, NFCP_TEST_PARAM_DIGEST_NONE)));
    PASS();
}

TEST nfcp_test_get_identity_loading(
    void)
{
    uint8_t req[] = {0x12, 0x00, 0x23};
    uint8_t expected[NFCP_PACKET_BUFFER_SIZE];

    nfcp_test_load();
    CHECK_CALL(nfcp_test_handle(req, sizeof(req), expected, nfcp_test_identity(expected, 0x23, NULL)));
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

/* @verifies nffwmgt-ctl-6@1 */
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
    CHECK_CALL(nfcp_test_handle_hex("12 01 30", "13 01 30 00 00 00 00 00 00 00 00"));
    identity_stage_started();
    CHECK_CALL(nfcp_test_handle_hex("12 01 30", "13 01 30 00 00 00 01 00 00 00 00"));
    PASS();
}

/* @verifies nffwmgt-ctl-6@1 */
TEST nfcp_test_get_load_complete(
    void)
{
    nfcp_test_load();
    identity_stage_started();
    identity_stage_started();
    identity_load_complete();
    CHECK_CALL(nfcp_test_handle_hex("12 01 31", "13 01 31 00 01 00 02 00 00 00 00"));
    PASS();
}

TEST nfcp_test_get_load_link(
    void)
{
    nfcp_test_load();
    identity_load_stop_link("No link x.y", "b1");
    CHECK_CALL(
        nfcp_test_handle_hex("12 01 32", "13 01 32 00 03 00 00 00 00 00 00 00 4e 6f 20 6c 69 6e 6b 20 78 2e 79"));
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
    identity_load_stop_config(path, 0x01020304, NFCP_TEST_REASON_47, NULL);
    i = snprintf(expected, sizeof(expected), "13 01 34 00 02 00 00 01 02 03 04");
    for (; i < 3 * (11 + 69) - 1; i += 3) {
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
    uint8_t expected[17] = {0x13, 0x02, 0x40, 0x00};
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
    expected[16] = 2;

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
    CHECK_CALL(nfcp_test_handle_hex(
        nfcp_test_examples[15].packet,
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

    i = snprintf(
        expected,
        sizeof(expected),
        "13 03 54 00 00 02 00 00 00 00 00 00 00 00 00 00 00 00 "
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
    CHECK_CALL(nfcp_test_handle_hex(
        "12 03 56 00 01", "13 03 56 00 00 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 63 74 72 6c"));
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
    static const uint8_t chip_id[12] = {0x2e, 0x00, 0x39, 0x00, 0x0b, 0x51, 0x37, 0x31, 0x34, 0x34, 0x30, 0x36};
    uint8_t buf[NFCP_MAX_PACKET_LENGTH];
    int len = nfcp_cls_state_pkt_chip_id_resp_pack(
        buf,
        sizeof(buf),
        &(const nfcp_cls_state_pkt_chip_id_resp_t) {
            .status = NFCP_STATUS_OK,
            .id = chip_id,
            .id_len = sizeof(chip_id),
        });

    CHECK_CALL(nfcp_test_compare("00 2e 00 39 00 0b 51 37 31 34 34 30 36", buf, len));
    PASS();
}

/*
 * GET_RESOURCE and GET_PERIPHERAL on the tables of the native chip: the resources pin_a00 .. pin_a15 and pin_none,
 * numbered by name, and the peripherals host_pins, host_pins2, host_socket, host_stdio and host_unusable
 */
TEST nfcp_test_get_resource(
    void)
{
    /* pin_a00, pin_a15: type 1 (pin), taken once */
    CHECK_CALL(
        nfcp_test_handle_hex("06 01 31 00 00 00 00 00", "07 01 31 00 00 00 00 00 00 01 00 01 70 69 6e 5f 61 30 30"));
    CHECK_CALL(
        nfcp_test_handle_hex("06 01 32 00 0f 00 00 00", "07 01 32 00 0f 00 00 00 00 01 00 01 70 69 6e 5f 61 31 35"));
    /* pin_none, last: any number of slots */
    CHECK_CALL(
        nfcp_test_handle_hex("06 01 33 00 10 00 00 00", "07 01 33 00 10 00 00 00 00 01 ff ff 70 69 6e 5f 6e 6f 6e 65"));
    /* Beyond the last resource, and an unknown field: the object reference only */
    CHECK_CALL(nfcp_test_handle_hex("06 01 34 00 11 00 00 00", "07 01 34 00 11 00 00 00"));
    CHECK_CALL(nfcp_test_handle_hex("06 01 35 00 00 01 00 00", "07 01 35 00 00 01 00 00"));
    PASS();
}

TEST nfcp_test_get_peripheral(
    void)
{
    /* host_pins: type gpio, 2 slots, 6 options */
    CHECK_CALL(nfcp_test_handle_hex(
        "06 02 41 00 00 00 00 00", "07 02 41 00 00 00 00 00 01 00 02 00 06 68 6f 73 74 5f 70 69 6e 73"));
    /* Options 0 and 3: pin_none of slots 0 and 1; option 5: pin_a01 of slot 1 */
    CHECK_CALL(
        nfcp_test_handle_hex("06 02 42 00 00 01 00 00", "07 02 42 00 00 01 00 00 00 00 70 69 6e 5f 6e 6f 6e 65"));
    CHECK_CALL(
        nfcp_test_handle_hex("06 02 43 00 00 01 00 03", "07 02 43 00 00 01 00 03 00 01 70 69 6e 5f 6e 6f 6e 65"));
    CHECK_CALL(nfcp_test_handle_hex("06 02 44 00 00 01 00 05", "07 02 44 00 00 01 00 05 00 01 70 69 6e 5f 61 30 31"));
    /* Beyond the last option */
    CHECK_CALL(nfcp_test_handle_hex("06 02 45 00 00 01 00 06", "07 02 45 00 00 01 00 06"));
    /* host_stdio: type serial, no slots and no options */
    CHECK_CALL(nfcp_test_handle_hex(
        "06 02 46 00 03 00 00 00", "07 02 46 00 03 00 00 00 02 00 00 00 00 68 6f 73 74 5f 73 74 64 69 6f"));
    CHECK_CALL(nfcp_test_handle_hex("06 02 47 00 03 01 00 00", "07 02 47 00 03 01 00 00"));
    /* Beyond the last peripheral */
    CHECK_CALL(nfcp_test_handle_hex("06 02 48 00 05 00 00 00", "07 02 48 00 05 00 00 00"));
    PASS();
}

/* The disks of FILE in RAM, 256 KiB each */
#define NFCP_TEST_DISK_SECTORS 512

typedef struct {
    uint8_t data[NFCP_TEST_DISK_SECTORS * FF_MAX_SS];
} nfcp_test_disk_t;

static nfcp_test_disk_t nfcp_test_disk_ext;
static nfcp_test_disk_t nfcp_test_disk_int;

static int nfcp_test_disk_initialize(
    void *storage)
{
    return 0;
}

static bool nfcp_test_disk_is_ready(
    void *storage)
{
    return true;
}

static int nfcp_test_disk_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    nfcp_test_disk_t *disk = storage;

    if (sector + count > NFCP_TEST_DISK_SECTORS) {
        return -1;
    }
    memcpy(dst, &disk->data[sector * FF_MAX_SS], count * FF_MAX_SS);
    return 0;
}

static int nfcp_test_disk_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    nfcp_test_disk_t *disk = storage;

    if (sector + count > NFCP_TEST_DISK_SECTORS) {
        return -1;
    }
    memcpy(&disk->data[sector * FF_MAX_SS], src, count * FF_MAX_SS);
    return 0;
}

static int nfcp_test_disk_sync(
    void *storage)
{
    return 0;
}

static int nfcp_test_disk_get_sector_count(
    void *storage,
    uint32_t *count)
{
    *count = NFCP_TEST_DISK_SECTORS;
    return 0;
}

static const disk_driver_t nfcp_test_driver_ext = {
    .read_only = false,
    .initialize = nfcp_test_disk_initialize,
    .is_ready = nfcp_test_disk_is_ready,
    .read = nfcp_test_disk_read,
    .write = nfcp_test_disk_write,
    .sync = nfcp_test_disk_sync,
    .get_sector_count = nfcp_test_disk_get_sector_count,
};

/* Not constant: read-only once the test has written its files */
static disk_driver_t nfcp_test_driver_int = {
    .read_only = false,
    .initialize = nfcp_test_disk_initialize,
    .is_ready = nfcp_test_disk_is_ready,
    .read = nfcp_test_disk_read,
    .write = nfcp_test_disk_write,
    .sync = nfcp_test_disk_sync,
    .get_sector_count = nfcp_test_disk_get_sector_count,
};

/**
 * CRC-32/ISO-HDLC bit by bit, independent of lib/crc32.c
 */
static uint32_t nfcp_test_crc32(
    const uint8_t *data,
    size_t len)
{
    uint32_t crc = 0xffffffff;
    size_t i;
    int bit;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++) {
            crc = (crc & 1) ? (crc >> 1) ^ 0xedb88320 : crc >> 1;
        }
    }
    return ~crc;
}

/* The last response to nfcp_test_file(): header and payload */
static uint8_t nfcp_test_resp[NFCP_PACKET_BUFFER_SIZE];
static int nfcp_test_resp_len;
static uint8_t nfcp_test_seq;

/* Fields of the response payload, after the status byte at offset 3 */
#define NFCP_TEST_RESP_U8(_offset)  (nfcp_test_resp[NFCP_PKT_HDR_CALL_LEN + (_offset)])
#define NFCP_TEST_RESP_U32(_offset) nfcp_test_get_u32(&nfcp_test_resp[NFCP_PKT_HDR_CALL_LEN + (_offset)])

/**
 * Sends a request of class cls and op with the payload fixed, then tail, and checks the header and the status of
 * the response, which stays in nfcp_test_resp
 */
static enum greatest_test_res nfcp_test_request(
    uint8_t cls,
    uint8_t op,
    const void *fixed,
    int fixed_len,
    const void *tail,
    int tail_len,
    nfcp_status_t status)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    int len = nfcp_set_header(req, cls, op, true, false, ++nfcp_test_seq);

    memcpy(&req[len], fixed, (size_t) fixed_len);
    len += fixed_len;
    memcpy(&req[len], tail, (size_t) tail_len);
    len += tail_len;
    CHECK_CALL(nfcp_test_run(req, len, nfcp_test_resp, &nfcp_test_resp_len));
    ASSERT_GTE(nfcp_test_resp_len, NFCP_PKT_HDR_CALL_LEN + 1);
    ASSERT_EQ_FMT(req[0] | 1u, (unsigned) nfcp_test_resp[0], "0x%02x");
    ASSERT_EQ(op, nfcp_test_resp[1]);
    ASSERT_EQ(nfcp_test_seq, nfcp_test_resp[2]);
    ASSERT_EQ_FMT((unsigned) status, (unsigned) NFCP_TEST_RESP_U8(0), "%u");
    if (status != NFCP_STATUS_OK) {
        ASSERT_EQ(NFCP_PKT_HDR_CALL_LEN + 1, nfcp_test_resp_len);
    }
    PASS();
}

/**
 * nfcp_test_request() of class FILE
 */
static enum greatest_test_res nfcp_test_file(
    uint8_t op,
    const void *fixed,
    int fixed_len,
    const void *tail,
    int tail_len,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_request(NFCP_CLS_FILE, op, fixed, fixed_len, tail, tail_len, status));
    PASS();
}

/**
 * nfcp_test_file() of a request of a path alone: STAT, REMOVE, MKDIR
 */
static enum greatest_test_res nfcp_test_file_path(
    uint8_t op,
    const char *path,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_file(op, "", 0, path, (int) strlen(path), status));
    PASS();
}

/**
 * nfcp_test_file() of a request of one byte, then a path: OPEN, RENAME
 */
static enum greatest_test_res nfcp_test_file_byte_path(
    uint8_t op,
    uint8_t byte,
    const char *path,
    int path_len,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_file(op, &byte, 1, path, path_len, status));
    PASS();
}

static enum greatest_test_res nfcp_test_file_open(
    uint8_t mode,
    const char *path,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_file_byte_path(NFCP_CLS_FILE_OP_OPEN, mode, path, (int) strlen(path), status));
    PASS();
}

/**
 * RENAME of from to to
 */
static enum greatest_test_res nfcp_test_file_rename(
    uint8_t flags,
    const char *from,
    const char *to,
    nfcp_status_t status)
{
    char paths[2 * NFCP_CLS_FILE_PATH_MAX + 2];
    int len = snprintf(paths, sizeof(paths), "%s%c%s", from, '\0', to);

    CHECK_CALL(nfcp_test_file_byte_path(NFCP_CLS_FILE_OP_RENAME, flags, paths, len, status));
    PASS();
}

static enum greatest_test_res nfcp_test_file_write(
    uint32_t offset,
    const void *data,
    int len,
    nfcp_status_t status)
{
    uint8_t fixed[8];

    nfcp_test_u32(fixed, offset);
    nfcp_test_u32(&fixed[4], nfcp_test_crc32(data, (size_t) len));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_WRITE, fixed, sizeof(fixed), data, len, status));
    PASS();
}

/**
 * READ of the open file; checks that the response holds expected_len bytes and their CRC-32, and copies them to data
 */
static enum greatest_test_res nfcp_test_file_read(
    uint32_t offset,
    uint16_t length,
    uint8_t *data,
    int expected_len)
{
    uint8_t fixed[6];
    int len;

    nfcp_test_u32(fixed, offset);
    fixed[4] = (uint8_t) (length >> 8);
    fixed[5] = (uint8_t) length;
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_READ, fixed, sizeof(fixed), "", 0, NFCP_STATUS_OK));
    len = nfcp_test_resp_len - NFCP_PKT_HDR_CALL_LEN - NFCP_CLS_FILE_PKT_READ_RESP_LEN;
    ASSERT_EQ(expected_len, len);
    memcpy(data, &nfcp_test_resp[NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_FILE_PKT_READ_RESP_LEN], (size_t) len);
    ASSERT_EQ_FMT(nfcp_test_crc32(data, (size_t) len), NFCP_TEST_RESP_U32(1), "0x%08x");
    PASS();
}

static enum greatest_test_res nfcp_test_file_close(
    void)
{
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_CLOSE, "", 0, "", 0, NFCP_STATUS_OK));
    PASS();
}

/**
 * CHECKSUM of path; checks covered and the CRC-32 of expected, which holds covered bytes
 */
static enum greatest_test_res nfcp_test_file_checksum(
    const char *path,
    uint32_t offset,
    uint32_t length,
    const uint8_t *expected,
    uint32_t covered)
{
    uint8_t fixed[8];

    nfcp_test_u32(fixed, offset);
    nfcp_test_u32(&fixed[4], length);
    CHECK_CALL(
        nfcp_test_file(NFCP_CLS_FILE_OP_CHECKSUM, fixed, sizeof(fixed), path, (int) strlen(path), NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_FILE_PKT_CHECKSUM_RESP_LEN, nfcp_test_resp_len);
    ASSERT_EQ(covered, NFCP_TEST_RESP_U32(1));
    /* The CRC-32 of 0 bytes is 0 */
    ASSERT_EQ_FMT(nfcp_test_crc32(expected, covered), NFCP_TEST_RESP_U32(5), "0x%08x");
    PASS();
}

/**
 * STAT of path; checks the entry
 */
static enum greatest_test_res nfcp_test_file_stat(
    const char *path,
    uint8_t type,
    uint8_t flags,
    uint32_t size)
{
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_STAT, path, NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_FILE_PKT_STAT_RESP_LEN, nfcp_test_resp_len);
    ASSERT_EQ(type, NFCP_TEST_RESP_U8(1));
    ASSERT_EQ_FMT(flags, NFCP_TEST_RESP_U8(2), "0x%02x");
    ASSERT_EQ(size, NFCP_TEST_RESP_U32(3));
    PASS();
}

/**
 * LIST of entry index of path; checks the entry and its name
 */
static enum greatest_test_res nfcp_test_file_list(
    const char *path,
    uint16_t index,
    uint8_t type,
    uint8_t flags,
    uint32_t size,
    const char *name)
{
    uint8_t fixed[2] = {(uint8_t) (index >> 8), (uint8_t) index};
    int name_len;

    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_LIST, fixed, sizeof(fixed), path, (int) strlen(path), NFCP_STATUS_OK));
    name_len = nfcp_test_resp_len - NFCP_PKT_HDR_CALL_LEN - NFCP_CLS_FILE_PKT_LIST_RESP_LEN;
    ASSERT_EQ(type, NFCP_TEST_RESP_U8(1));
    ASSERT_EQ_FMT(flags, NFCP_TEST_RESP_U8(2), "0x%02x");
    ASSERT_EQ(size, NFCP_TEST_RESP_U32(3));
    ASSERT_EQ(strlen(name), (size_t) name_len);
    ASSERT_MEM_EQ(name, &nfcp_test_resp[NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_FILE_PKT_LIST_RESP_LEN], (size_t) name_len);
    PASS();
}

/**
 * Writes a file through OPEN, WRITE and CLOSE, in chunks of the largest size
 */
static enum greatest_test_res nfcp_test_file_put(
    const char *path,
    const uint8_t *data,
    uint32_t len)
{
    /* The maximum packet size minus 11 */
    const uint32_t chunk = NFCP_MAX_PACKET_LENGTH - 11;
    uint32_t offset;

    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, path, NFCP_STATUS_OK));
    ASSERT_EQ(0, NFCP_TEST_RESP_U32(1));
    for (offset = 0; offset < len; offset += chunk) {
        CHECK_CALL(nfcp_test_file_write(
            offset, &data[offset], (int) ((len - offset < chunk) ? len - offset : chunk), NFCP_STATUS_OK));
    }
    CHECK_CALL(nfcp_test_file_close());
    PASS();
}

/**
 * Reads a file through OPEN, READ and CLOSE, and compares it with expected
 */
static enum greatest_test_res nfcp_test_file_get(
    const char *path,
    const uint8_t *expected,
    uint32_t len)
{
    /* The maximum packet size minus 8 */
    const uint32_t chunk = NFCP_MAX_PACKET_LENGTH - 8;
    uint8_t data[NFCP_MAX_PACKET_LENGTH];
    uint32_t offset;
    uint32_t n;

    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, path, NFCP_STATUS_OK));
    ASSERT_EQ(len, NFCP_TEST_RESP_U32(1));
    for (offset = 0; offset <= len; offset += chunk) {
        n = (len - offset < chunk) ? len - offset : chunk;
        /* A length above the chunk size gets the chunk size */
        CHECK_CALL(nfcp_test_file_read(offset, 1000, data, (int) n));
        ASSERT_MEM_EQ(&expected[offset], data, n);
    }
    CHECK_CALL(nfcp_test_file_close());
    PASS();
}

/**
 * Opens a session of id through MGMT SESSION_ID, or ends it with id 0
 */
static enum greatest_test_res nfcp_test_session(
    uint32_t id)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];

    CHECK_CALL(nfcp_test_call(req, nfcp_test_session_req(req, ++nfcp_test_seq, id)));
    ASSERT_EQ(id != 0, nfcp_cls_mgmt_has_session(nfcp_test_link));
    PASS();
}

/* A file of more than one CHECKSUM range */
#define NFCP_TEST_BIG_LEN 70000
static uint8_t nfcp_test_big[NFCP_TEST_BIG_LEN];

TEST nfcp_test_file_format(
    void)
{
    static BYTE work[FF_MAX_SS];
    const MKFS_PARM parm = {
        .fmt = FM_FAT,
    };
    FIL fil;
    UINT written;
    uint32_t i;

    ASSERT_EQ(0, cf_begin("/int/boot.nfnet"));
    disk_access_init();
    ASSERT_EQ(0, disk_access_register(&nfcp_test_driver_ext, "ext", &nfcp_test_disk_ext));
    ASSERT_EQ(0, disk_access_register(&nfcp_test_driver_int, "int", &nfcp_test_disk_int));
    /* `ext` has a USB disk, `int` none */
    disk_access_allow_export(disk_access_get("ext"));
    ASSERT_EQ(FR_OK, f_mkfs("/ext", &parm, work, sizeof(work)));
    ASSERT_EQ(FR_OK, f_mkfs("/int", &parm, work, sizeof(work)));
    ASSERT_EQ(FR_OK, f_open(&fil, "/int/boot.nfnet", FA_WRITE | FA_CREATE_NEW));
    ASSERT_EQ(FR_OK, f_write(&fil, nfcp_test_boot_cfg, sizeof(nfcp_test_boot_cfg) - 1, &written));
    ASSERT_EQ(FR_OK, f_close(&fil));
    nfcp_test_driver_int.read_only = true;

    for (i = 0; i < NFCP_TEST_BIG_LEN; i++) {
        nfcp_test_big[i] = (uint8_t) (i * 7 % 251);
    }
    /* The writes of FILE need a load that has ended */
    nfcp_test_load();
    identity_load_complete();
    PASS();
}

/* The examples of the internal disk, on the handlers */
TEST nfcp_test_file_examples_int(
    void)
{
    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E18")->packet, nfcp_test_example("E19")->packet));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E20")->packet, nfcp_test_example("E21")->packet));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E25")->packet, nfcp_test_example("E26")->packet));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E34")->packet, nfcp_test_example("E35")->packet));
    PASS();
}

/**
 * The deployment of section 7.3, with E22 to E24
 *
 * @verifies nffwmgt-file-1@1
 */
TEST nfcp_test_file_deploy(
    void)
{
    static const char old[] = "old\n";
    static const char rest[] = "mod sch_timer ctrl 1000\n";
    uint8_t data[NFCP_MAX_PACKET_LENGTH];
    char expected[64];
    int len = snprintf(expected, sizeof(expected), "%s%s", nfcp_test_chunk, rest);

    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext/nf", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext/nf", NFCP_STATUS_EXISTS));
    CHECK_CALL(nfcp_test_file_put("/ext/nf/main.nfnet", (const uint8_t *) old, sizeof(old) - 1));

    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/nf/main.tmp", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E22")->packet, nfcp_test_example("E23")->packet));
    CHECK_CALL(nfcp_test_file_write(sizeof(nfcp_test_chunk) - 1, rest, sizeof(rest) - 1, NFCP_STATUS_OK));
    /* Mode write allows READ before CLOSE */
    CHECK_CALL(nfcp_test_file_read(0, 112, data, len));
    ASSERT_MEM_EQ(expected, data, (size_t) len);
    CHECK_CALL(nfcp_test_file_close());

    CHECK_CALL(nfcp_test_file_rename(0, "/ext/nf/main.tmp", "/ext/nf/main.nfnet", NFCP_STATUS_EXISTS));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E24")->packet, "0b 06 0c 00"));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_STAT, "/ext/nf/main.tmp", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_stat("/ext/nf/main.nfnet", NFCP_CLS_FILE_TYPE_FILE, 0, (uint32_t) len));
    /* The handler again, which the stored reply does not cover: from is gone, and to stays */
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E24")->packet, "0b 06 0c 02"));
    CHECK_CALL(nfcp_test_file_get("/ext/nf/main.nfnet", (const uint8_t *) expected, (uint32_t) len));
    CHECK_CALL(nfcp_test_file_checksum(
        "/ext/nf/main.nfnet", 0, NFCP_CLS_FILE_CHECKSUM_MAX, (const uint8_t *) expected, (uint32_t) len));
    PASS();
}

TEST nfcp_test_file_checksum_ranges(
    void)
{
    CHECK_CALL(nfcp_test_file_put("/ext/big.bin", nfcp_test_big, NFCP_TEST_BIG_LEN));
    CHECK_CALL(nfcp_test_file_get("/ext/big.bin", nfcp_test_big, NFCP_TEST_BIG_LEN));
    CHECK_CALL(nfcp_test_file_checksum("/ext/big.bin", 0, 0xffffffff, nfcp_test_big, NFCP_CLS_FILE_CHECKSUM_MAX));
    CHECK_CALL(nfcp_test_file_checksum(
        "/ext/big.bin",
        NFCP_CLS_FILE_CHECKSUM_MAX,
        0xffffffff,
        &nfcp_test_big[NFCP_CLS_FILE_CHECKSUM_MAX],
        NFCP_TEST_BIG_LEN - NFCP_CLS_FILE_CHECKSUM_MAX));
    CHECK_CALL(nfcp_test_file_checksum("/ext/big.bin", NFCP_TEST_BIG_LEN, 0xffffffff, NULL, 0));
    CHECK_CALL(nfcp_test_file_checksum("/ext/big.bin", 0xffffffff, 10, NULL, 0));
    CHECK_CALL(nfcp_test_file_checksum("/ext/big.bin", 1, 10, &nfcp_test_big[1], 10));
    CHECK_CALL(nfcp_test_file_checksum("/ext/big.bin", 5, 0, NULL, 0));
    PASS();
}

TEST nfcp_test_file_list_dirs(
    void)
{
    static char long_name[160];
    static char path[200];
    FIL fil;

    /* The volumes, in the order of registration */
    CHECK_CALL(nfcp_test_file_list("/", 0, NFCP_CLS_FILE_TYPE_DIR, 0, 0, "ext"));
    CHECK_CALL(nfcp_test_file_list("/", 1, NFCP_CLS_FILE_TYPE_DIR, NFCP_CLS_FILE_FLAG_READ_ONLY, 0, "int"));
    CHECK_CALL(nfcp_test_file_list("/", 2, NFCP_CLS_FILE_TYPE_NONE, 0, 0, ""));
    CHECK_CALL(nfcp_test_file_list("/", 300, NFCP_CLS_FILE_TYPE_NONE, 0, 0, ""));

    /* In the order of creation; a lower index reads from the start again, a higher one continues */
    CHECK_CALL(nfcp_test_file_list("/ext", 0, NFCP_CLS_FILE_TYPE_DIR, 0, 0, "nf"));
    CHECK_CALL(nfcp_test_file_list("/ext", 1, NFCP_CLS_FILE_TYPE_FILE, 0, NFCP_TEST_BIG_LEN, "big.bin"));
    CHECK_CALL(nfcp_test_file_list("/ext", 2, NFCP_CLS_FILE_TYPE_NONE, 0, 0, ""));
    CHECK_CALL(nfcp_test_file_list("/ext", 3, NFCP_CLS_FILE_TYPE_NONE, 0, 0, ""));
    CHECK_CALL(nfcp_test_file_list("/ext", 1, NFCP_CLS_FILE_TYPE_FILE, 0, NFCP_TEST_BIG_LEN, "big.bin"));
    CHECK_CALL(nfcp_test_file_list("/ext", 0, NFCP_CLS_FILE_TYPE_DIR, 0, 0, "nf"));
    CHECK_CALL(nfcp_test_file_list("/ext/nf", 0, NFCP_CLS_FILE_TYPE_FILE, 0, 35, "main.nfnet"));
    CHECK_CALL(nfcp_test_file_list("/ext", 1, NFCP_CLS_FILE_TYPE_FILE, 0, NFCP_TEST_BIG_LEN, "big.bin"));
    CHECK_CALL(nfcp_test_file_list("/ext/nf", 1, NFCP_CLS_FILE_TYPE_NONE, 0, 0, ""));
    CHECK_CALL(nfcp_test_file_list(
        "/int",
        0,
        NFCP_CLS_FILE_TYPE_FILE,
        NFCP_CLS_FILE_FLAG_READ_ONLY,
        sizeof(nfcp_test_boot_cfg) - 1,
        "boot.nfnet"));
    /* Names compare without case within a volume */
    CHECK_CALL(nfcp_test_file_list("/ext/NF", 0, NFCP_CLS_FILE_TYPE_FILE, 0, 35, "main.nfnet"));

    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_LIST, "\0\0", 2, "/ext/big.bin", 12, NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_LIST, "\0\0", 2, "/ext/none", 9, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_LIST, "\0\0", 2, "/sd", 3, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_LIST, "\0\0", 2, "/ext/", 5, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_LIST, "\0", 1, "", 0, NFCP_STATUS_INVALID));

    /*
     * Names longer than the 118 bytes of a LIST response, made with FatFs, as a path of FILE has at most 60 bytes.
     * The second has a 2-byte character at bytes 117 and 118: cut before it.
     */
    ASSERT_EQ(FR_OK, f_mkdir("/ext/long"));
    /* Files that the firmware adds to a directory listed as empty show in the next list */
    CHECK_CALL(nfcp_test_file_list("/ext/long", 0, NFCP_CLS_FILE_TYPE_NONE, 0, 0, ""));
    memset(long_name, 'a', 118);
    long_name[118] = '\0';
    snprintf(path, sizeof(path), "/ext/long/%s", long_name);
    ASSERT_EQ(FR_OK, f_open(&fil, path, FA_WRITE | FA_CREATE_NEW));
    ASSERT_EQ(FR_OK, f_close(&fil));
    memcpy(&long_name[117], "\xc3\xa9", 2);
    memset(&long_name[119], 'b', 20);
    long_name[139] = '\0';
    snprintf(path, sizeof(path), "/ext/long/%s", long_name);
    ASSERT_EQ(FR_OK, f_open(&fil, path, FA_WRITE | FA_CREATE_NEW));
    ASSERT_EQ(FR_OK, f_close(&fil));

    memset(long_name, 'a', 118);
    long_name[118] = '\0';
    CHECK_CALL(nfcp_test_file_list("/ext/long", 0, NFCP_CLS_FILE_TYPE_FILE, 0, 0, long_name));
    ASSERT_EQ(NFCP_MAX_PACKET_LENGTH, nfcp_test_resp_len);
    long_name[117] = '\0';
    CHECK_CALL(nfcp_test_file_list("/ext/long", 1, NFCP_CLS_FILE_TYPE_FILE, NFCP_CLS_FILE_FLAG_NAME_CUT, 0, long_name));
    PASS();
}

typedef struct {
    const char *name;
    const char *path;
    /* 0: strlen(path) */
    int len;
    nfcp_status_t status;
} nfcp_test_path_t;

/* STAT of paths that break a rule, or name what does not exist */
static const nfcp_test_path_t nfcp_test_paths[] = {
    {"empty", "", 0, NFCP_STATUS_INVALID},
    {"root", "/", 0, NFCP_STATUS_INVALID},
    {"relative", "ext/nf", 0, NFCP_STATUS_INVALID},
    {"trailing_slash", "/ext/nf/", 0, NFCP_STATUS_INVALID},
    {"empty_component", "/ext//nf", 0, NFCP_STATUS_INVALID},
    {"dot", "/ext/./nf", 0, NFCP_STATUS_INVALID},
    {"dotdot", "/ext/nf/..", 0, NFCP_STATUS_INVALID},
    {"backslash", "/ext/nf\\main.nfnet", 0, NFCP_STATUS_INVALID},
    {"nul", "/ext/n\0f", 8, NFCP_STATUS_INVALID},
    {"61_bytes", "/ext/12345678901234567890123456789012345678901234567890123456", 0, NFCP_STATUS_INVALID},
    {"60_bytes", "/ext/1234567890123456789012345678901234567890123456789012345", 0, NFCP_STATUS_NOT_FOUND},
    {"dot_name", "/ext/.nf", 0, NFCP_STATUS_NOT_FOUND},
    {"volume_case", "/EXT/nf", 0, NFCP_STATUS_NOT_FOUND},
    {"unknown_volume", "/sd/nf", 0, NFCP_STATUS_NOT_FOUND},
    {"no_dir", "/ext/none/main.nfnet", 0, NFCP_STATUS_NOT_FOUND},
};

TEST nfcp_test_file_stat_path(
    const nfcp_test_path_t *test)
{
    int len = (test->len != 0) ? test->len : (int) strlen(test->path);

    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_STAT, "", 0, test->path, len, test->status));
    PASS();
}

TEST nfcp_test_file_stat_entries(
    void)
{
    CHECK_CALL(nfcp_test_file_stat("/ext", NFCP_CLS_FILE_TYPE_DIR, 0, 0));
    CHECK_CALL(nfcp_test_file_stat("/int", NFCP_CLS_FILE_TYPE_DIR, NFCP_CLS_FILE_FLAG_READ_ONLY, 0));
    CHECK_CALL(nfcp_test_file_stat("/ext/nf", NFCP_CLS_FILE_TYPE_DIR, 0, 0));
    CHECK_CALL(nfcp_test_file_stat("/ext/NF/MAIN.NFNET", NFCP_CLS_FILE_TYPE_FILE, 0, 35));
    CHECK_CALL(nfcp_test_file_stat(
        "/int/boot.nfnet", NFCP_CLS_FILE_TYPE_FILE, NFCP_CLS_FILE_FLAG_READ_ONLY, sizeof(nfcp_test_boot_cfg) - 1));
    PASS();
}

/* @verifies nffwmgt-file-1@1 */
TEST nfcp_test_file_errors(
    void)
{
    static const uint8_t read_req[6] = {0, 0, 0, 0, 0, 10};
    static const uint8_t write_bad_crc[8] = {0, 0, 0, 0, 0x12, 0x34, 0x56, 0x78};
    uint8_t data[NFCP_MAX_PACKET_LENGTH];

    /* No open file */
    CHECK_CALL(nfcp_test_file_close());
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_READ, read_req, sizeof(read_req), "", 0, NFCP_STATUS_NOT_OPEN));
    CHECK_CALL(nfcp_test_file_write(0, "abc", 3, NFCP_STATUS_NOT_OPEN));

    /* Malformed */
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_READ, read_req, 5, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_READ, read_req, 6, "x", 1, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_WRITE, write_bad_crc, 8, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_WRITE, write_bad_crc, 7, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_CLOSE, "", 0, "x", 1, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_OPEN, "", 0, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_open(2, "/ext/w.bin", NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_CHECKSUM, write_bad_crc, 7, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_RENAME, "", 0, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_rename(2, "/ext/nf/main.nfnet", "/ext/nf/x.nfnet", NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_byte_path(NFCP_CLS_FILE_OP_RENAME, 0, "/ext/nf/main.nfnet", 18, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/", NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext/a/../b", NFCP_STATUS_INVALID));

    /* Directories where a file is needed */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/nf", NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/nf", NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext", NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_CHECKSUM, write_bad_crc, 8, "/ext/nf", 7, NFCP_STATUS_DENIED));

    /* What does not exist */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/none", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/none/w.bin", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_CHECKSUM, write_bad_crc, 8, "/ext/none", 9, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext/none/d", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/none", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/none", "/ext/w.bin", NFCP_STATUS_NOT_FOUND));

    /* Writes: the CRC first, then the mode, then the offset; never a gap */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/w.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_WRITE, write_bad_crc, 8, "abc", 3, NFCP_STATUS_CHECKSUM));
    CHECK_CALL(nfcp_test_file_read(0, 10, data, 0));
    CHECK_CALL(nfcp_test_file_write(1, "abc", 3, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_test_file_write(0, "abc", 3, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(3, "de", 2, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(1, "X", 1, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(6, "f", 1, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_test_file_read(0, 10, data, 5));
    ASSERT_MEM_EQ("aXcde", data, 5);
    /* At and after the end: 0 bytes, and the file does not grow */
    CHECK_CALL(nfcp_test_file_read(5, 10, data, 0));
    CHECK_CALL(nfcp_test_file_read(1000, 10, data, 0));
    CHECK_CALL(nfcp_test_file_read(3, 0, data, 0));

    /* An open file blocks RENAME and REMOVE */
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/w.bin", "/ext/w2.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/w.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_close());
    CHECK_CALL(nfcp_test_file_stat("/ext/w.bin", NFCP_CLS_FILE_TYPE_FILE, 0, 5));

    /* Mode read */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/w.bin", NFCP_STATUS_OK));
    ASSERT_EQ(5, NFCP_TEST_RESP_U32(1));
    CHECK_CALL(nfcp_test_file_write(0, "abc", 3, NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file_close());

    /* RENAME */
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/w.bin", "/int/w.bin", NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/w.bin", "/ext/none/w.bin", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_rename(NFCP_CLS_FILE_RENAME_REPLACE, "/ext/w.bin", "/ext/nf", NFCP_STATUS_EXISTS));
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/w.bin", "/ext/nf", NFCP_STATUS_EXISTS));
    CHECK_CALL(nfcp_test_file_stat("/ext/nf", NFCP_CLS_FILE_TYPE_DIR, 0, 0));
    /* Onto itself, in other case: renamed, not removed */
    CHECK_CALL(nfcp_test_file_rename(NFCP_CLS_FILE_RENAME_REPLACE, "/ext/w.bin", "/ext/W.BIN", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_stat("/ext/w.bin", NFCP_CLS_FILE_TYPE_FILE, 0, 5));
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/w.bin", "/ext/w2.bin", NFCP_STATUS_OK));

    /* REMOVE and MKDIR */
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/nf", NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/w2.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/w2.bin", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext/d", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext", NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/d", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_STAT, "/ext/d", NFCP_STATUS_NOT_FOUND));
    PASS();
}

/**
 * @verifies nffwplt-stor-1@1
 * @verifies nffwmgt-file-1@1
 */
TEST nfcp_test_file_read_only(
    void)
{
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/int/new.nfnet", NFCP_STATUS_READ_ONLY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/int/d", NFCP_STATUS_READ_ONLY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/int/boot.nfnet", NFCP_STATUS_READ_ONLY));
    CHECK_CALL(nfcp_test_file_rename(0, "/int/boot.nfnet", "/int/b.nfnet", NFCP_STATUS_READ_ONLY));
    CHECK_CALL(
        nfcp_test_file_rename(NFCP_CLS_FILE_RENAME_REPLACE, "/int/none", "/int/boot.nfnet", NFCP_STATUS_READ_ONLY));
    /* A file of a read-only volume opens in mode read only */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/int/boot.nfnet", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(0, "abc", 3, NFCP_STATUS_DENIED));
    CHECK_CALL(nfcp_test_file_close());
    CHECK_CALL(
        nfcp_test_file_get("/int/boot.nfnet", (const uint8_t *) nfcp_test_boot_cfg, sizeof(nfcp_test_boot_cfg) - 1));
    PASS();
}

/* @verifies nffwmgt-file-3@1 */
TEST nfcp_test_file_busy(
    void)
{
    /* A load that runs blocks the writes, and nothing else */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/b.bin", NFCP_STATUS_OK));
    nfcp_test_load();
    CHECK_CALL(nfcp_test_file_write(0, "abc", 3, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_close());
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/b.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext/d", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/b.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/b.bin", "/ext/c.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_stat("/ext/b.bin", NFCP_CLS_FILE_TYPE_FILE, 0, 0));
    CHECK_CALL(nfcp_test_file_list("/ext/nf", 0, NFCP_CLS_FILE_TYPE_FILE, 0, 35, "main.nfnet"));
    CHECK_CALL(nfcp_test_file_checksum("/ext/big.bin", 1, 10, &nfcp_test_big[1], 10));
    CHECK_CALL(nfcp_test_file_get("/ext/big.bin", nfcp_test_big, NFCP_TEST_BIG_LEN));
    identity_load_complete();
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/b.bin", NFCP_STATUS_OK));
    PASS();
}

TEST nfcp_test_file_session(
    void)
{
    uint8_t data[NFCP_MAX_PACKET_LENGTH];

    /* OPEN closes the open file first, which writes its data */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/s.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(0, "xy", 2, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/big.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_stat("/ext/s.bin", NFCP_CLS_FILE_TYPE_FILE, 0, 2));

    /* CHECKSUM leaves the open file as it is, also for the same file */
    CHECK_CALL(nfcp_test_file_checksum("/ext/big.bin", 100, 50, &nfcp_test_big[100], 50));
    CHECK_CALL(nfcp_test_file_read(10, 10, data, 10));
    ASSERT_MEM_EQ(&nfcp_test_big[10], data, 10);

    /* An OPEN that fails leaves no file open */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/none", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_READ, "\0\0\0\0\0\x0a", 6, "", 0, NFCP_STATUS_NOT_OPEN));

    /* Data written to the open file counts for CHECKSUM from CLOSE on */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/s.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(0, "hello", 5, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_checksum("/ext/s.bin", 0, 100, NULL, 0));
    CHECK_CALL(nfcp_test_file_read(0, 10, data, 5));
    ASSERT_MEM_EQ("hello", data, 5);

    /* The end of the session closes the open file, which writes its data */
    CHECK_CALL(nfcp_test_session(0));
    CHECK_CALL(nfcp_test_file_checksum("/ext/s.bin", 0, 100, (const uint8_t *) "hello", 5));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_READ, "\0\0\0\0\0\x0a", 6, "", 0, NFCP_STATUS_NOT_OPEN));

    /* Without a session: OPEN refused, the rest served */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/s.bin", NFCP_STATUS_NO_SESSION));
    CHECK_CALL(nfcp_test_file_stat("/ext/s.bin", NFCP_CLS_FILE_TYPE_FILE, 0, 5));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/s.bin", NFCP_STATUS_OK));
    PASS();
}

/**
 * EXPORT of the volume name
 */
static enum greatest_test_res nfcp_test_file_export_name(
    const char *name,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_EXPORT, "", 0, name, (int) strlen(name), status));
    PASS();
}

TEST nfcp_test_file_export(
    void)
{
    /* The disk as the host leaves it */
    static uint8_t image[sizeof(nfcp_test_disk_ext.data)];

    CHECK_CALL(nfcp_test_file_export_name("ext", NFCP_STATUS_NO_SESSION));
    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_file_export_name("", NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_export_name("/ext", NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_EXPORT, "", 0, "ext\0", 4, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_file_export_name("sd", NFCP_STATUS_NOT_FOUND));
    /* No USB disk */
    CHECK_CALL(nfcp_test_file_export_name("int", NFCP_STATUS_NOT_FOUND));
    nfcp_test_load();
    CHECK_CALL(nfcp_test_file_export_name("ext", NFCP_STATUS_BUSY));
    identity_load_complete();

    memcpy(image, nfcp_test_disk_ext.data, sizeof(image));
    CHECK_CALL(nfcp_test_file_put("/ext/e.bin", (const uint8_t *) "abc", 3));
    /* An open file of the volume blocks it, in any mode */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/e.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_export_name("ext", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_close());
    ASSERT_EQ(DISK_ACCESS_OWNER_TARGET, disk_access_get_owner(disk_access_get("ext")));

    /* The DIR of LIST stays open across the handover */
    CHECK_CALL(nfcp_test_file_list("/ext", 0, NFCP_CLS_FILE_TYPE_DIR, 0, 0, "nf"));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E36")->packet, nfcp_test_example("E37")->packet));
    ASSERT_EQ(DISK_ACCESS_OWNER_HOST, disk_access_get_owner(disk_access_get("ext")));
    /* Again: no change */
    CHECK_CALL(nfcp_test_file_export_name("ext", NFCP_STATUS_OK));
    ASSERT_EQ(DISK_ACCESS_OWNER_HOST, disk_access_get_owner(disk_access_get("ext")));

    /* The volume is the host's; the root and the other volumes stay */
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_STAT, "/ext", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_STAT, "/ext/e.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, "/ext/e.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/f.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_MKDIR, "/ext/d", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/e.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/e.bin", "/ext/g.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_LIST, "\0\1", 2, "/ext", 4, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_CHECKSUM, "\0\0\0\0\0\0\0\x0a", 8, "/ext/e.bin", 10, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_list("/", 0, NFCP_CLS_FILE_TYPE_DIR, 0, 0, "ext"));
    CHECK_CALL(nfcp_test_file_stat(
        "/int/boot.nfnet", NFCP_CLS_FILE_TYPE_FILE, NFCP_CLS_FILE_FLAG_READ_ONLY, sizeof(nfcp_test_boot_cfg) - 1));

    /* The host removes e.bin, and ejects the disk */
    memcpy(nfcp_test_disk_ext.data, image, sizeof(image));
    disk_access_reclaim(disk_access_get("ext"));

    /* The volume as the host left it; LIST continues after the export */
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_STAT, "/ext/e.bin", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_file_list("/ext", 1, NFCP_CLS_FILE_TYPE_FILE, 0, NFCP_TEST_BIG_LEN, "big.bin"));
    CHECK_CALL(nfcp_test_file_get("/ext/big.bin", nfcp_test_big, NFCP_TEST_BIG_LEN));
    CHECK_CALL(nfcp_test_session(0));
    PASS();
}

/**
 * Checks that the file path, open for writing on the other link, cannot be changed
 */
static enum greatest_test_res nfcp_test_file_refused(
    const char *path)
{
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, path, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_rename(0, path, "/ext/new.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_rename(NFCP_CLS_FILE_RENAME_REPLACE, path, "/ext/o.bin", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_rename(NFCP_CLS_FILE_RENAME_REPLACE, "/ext/o.bin", path, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, path, NFCP_STATUS_BUSY));
    /* A target that stays, and a RENAME sent anew, whose from is gone */
    CHECK_CALL(nfcp_test_file_rename(0, "/ext/o.bin", path, NFCP_STATUS_EXISTS));
    CHECK_CALL(nfcp_test_file_rename(NFCP_CLS_FILE_RENAME_REPLACE, "/ext/none", path, NFCP_STATUS_NOT_FOUND));
    PASS();
}

/* A file open for writing in one session is BUSY for the changes of another, under each of its names */
static enum greatest_test_res nfcp_test_file_open_elsewhere_run(
    void)
{
    static const char path[] = "/ext/longer name.bin";
    char short_path[8 + FF_SFN_BUF];
    FILINFO fno;

    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, path, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(0, "hello", 5, NFCP_STATUS_OK));
    ASSERT_EQ(FR_OK, f_stat(path, &fno));
    ASSERT(strchr(fno.altname, '~') != NULL);
    snprintf(short_path, sizeof(short_path), "/ext/%s", fno.altname);

    nfcp_test_link = &nfcp_test_nfcp_other;
    CHECK_CALL(nfcp_test_session(0x5678abcd));
    CHECK_CALL(nfcp_test_file_put("/ext/o.bin", (const uint8_t *) "other", 5));
    CHECK_CALL(nfcp_test_file_refused(path));
    CHECK_CALL(nfcp_test_file_refused("/ext/LONGER Name.BIN"));
    CHECK_CALL(nfcp_test_file_refused(short_path));
    CHECK_CALL(nfcp_test_file_get("/ext/o.bin", (const uint8_t *) "other", 5));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_STAT, "/ext/new.bin", NFCP_STATUS_NOT_FOUND));

    /* The operations that change nothing; the size on the disk is 0 until the close */
    CHECK_CALL(nfcp_test_file_stat(path, NFCP_CLS_FILE_TYPE_FILE, 0, 0));
    CHECK_CALL(nfcp_test_file_list("/ext", 0, NFCP_CLS_FILE_TYPE_DIR, 0, 0, "nf"));
    CHECK_CALL(nfcp_test_file_checksum(path, 0, 100, NULL, 0));
    CHECK_CALL(nfcp_test_file_get(path, (const uint8_t *) "", 0));
    /* Other files, and a file of the refused session */
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/p.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, path, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, "/ext/p.bin", NFCP_STATUS_OK));

    /* The writer goes on, reopens its file, and ends with CLOSE */
    nfcp_test_link = &nfcp_test_nfcp;
    CHECK_CALL(nfcp_test_file_write(5, " world", 6, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_close());
    CHECK_CALL(nfcp_test_file_get(path, (const uint8_t *) "hello world", 11));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, path, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, path, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_close());
    nfcp_test_link = &nfcp_test_nfcp_other;
    CHECK_CALL(nfcp_test_file_rename(NFCP_CLS_FILE_RENAME_REPLACE, "/ext/o.bin", path, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_get(path, (const uint8_t *) "other", 5));

    /* The end of the session of the writer frees the file; a file open for reading is not protected */
    nfcp_test_link = &nfcp_test_nfcp;
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, path, NFCP_STATUS_OK));
    nfcp_test_link = &nfcp_test_nfcp_other;
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, path, NFCP_STATUS_BUSY));
    nfcp_test_link = &nfcp_test_nfcp;
    CHECK_CALL(nfcp_test_session(0));
    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_READ, path, NFCP_STATUS_OK));
    nfcp_test_link = &nfcp_test_nfcp_other;
    CHECK_CALL(nfcp_test_file_path(NFCP_CLS_FILE_OP_REMOVE, path, NFCP_STATUS_OK));
    PASS();
}

/**
 * Ends both sessions after a failure too: the later tests take no open file
 *
 * @verifies nffwmgt-file-3@1
 */
TEST nfcp_test_file_open_elsewhere(
    void)
{
    enum greatest_test_res res = nfcp_test_file_open_elsewhere_run();

    nfcp_test_link = &nfcp_test_nfcp_other;
    nfcp_test_session(0);
    nfcp_test_link = &nfcp_test_nfcp;
    nfcp_test_session(0);
    return res;
}

TEST nfcp_test_reset_no_session(
    void)
{
    CHECK_CALL(nfcp_test_session(0));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E31")->packet, nfcp_test_example("E33")->packet));
    /* A payload is ignored */
    CHECK_CALL(nfcp_test_handle_hex("02 04 11 00", "03 04 11 01"));
    PASS();
}

/* @verifies nffwmgt-ctl-3@2 */
TEST nfcp_test_reset_session(
    void)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    char expected[64];
    int req_len = nfcp_test_hex(req, nfcp_test_example("E31")->packet);

    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/r.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(0, "abc", 3, NFCP_STATUS_OK));

    if (setjmp(nfcp_test_reset_jmp) == 0) {
        nfcp_test_reset_armed = true;
        nfcp_test_call(req, req_len);
        nfcp_test_reset_armed = false;
        FAILm("No drain of the transmitter before the restart");
    }

    /* The response, then the abort sequence of the end of the session, before the drain */
    snprintf(expected, sizeof(expected), "%s 7d 7e", nfcp_test_example("E32")->frame);
    CHECK_CALL(nfcp_test_compare(expected, nfcp_test_sent, nfcp_test_sent_len));
    ASSERT(!nfcp_cls_mgmt_has_session(&nfcp_test_nfcp));
    /* The end of the session closed the open file, which wrote its data */
    CHECK_CALL(nfcp_test_file_stat("/ext/r.bin", NFCP_CLS_FILE_TYPE_FILE, 0, 3));
    CHECK_CALL(nfcp_test_file(NFCP_CLS_FILE_OP_READ, "\0\0\0\0\0\x0a", 6, "", 0, NFCP_STATUS_NOT_OPEN));
    PASS();
}

/**
 * The results of BOOTLOADER in the order of the specification: no session, not supported, blocked, restart
 *
 * @verifies nffwmgt-ctl-3@2
 */
TEST nfcp_test_bootloader_refused(
    void)
{
    int drains = nfcp_test_drains;

    CHECK_CALL(nfcp_test_session(0));
    nfcp_test_prohibit_write = true;
    CHECK_CALL(nfcp_test_handle_hex("02 05 1c", "03 05 1c 01"));
    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E56")->packet, nfcp_test_example("E58")->packet));
    nfcp_test_has_bootloader = true;
    CHECK_CALL(nfcp_test_handle_hex("02 05 1d", "03 05 1d 02"));
    nfcp_test_prohibit_write = false;
    /* The input is not available yet */
    nfcp_test_nfcp.prohibit_write = NULL;
    CHECK_CALL(nfcp_test_handle_hex("02 05 1f", "03 05 1f 02"));
    nfcp_test_nfcp.prohibit_write = &nfcp_test_prohibit_write;
    CHECK_CALL(nfcp_test_session(0));
    CHECK_CALL(nfcp_test_handle_hex("02 05 1e", "03 05 1e 01"));
    nfcp_test_has_bootloader = false;
    ASSERT_EQ(drains, nfcp_test_drains);
    PASS();
}

/* @verifies nffwmgt-ctl-3@2 */
TEST nfcp_test_bootloader_session(
    void)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    char expected[64];
    int req_len = nfcp_test_hex(req, nfcp_test_example("E56")->packet);
    int drains = nfcp_test_drains;

    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/b.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_file_write(0, "abc", 3, NFCP_STATUS_OK));

    nfcp_test_has_bootloader = true;
    if (setjmp(nfcp_test_reset_jmp) == 0) {
        nfcp_test_call(req, req_len);
        FAILm("No restart in the boot loader");
    }
    nfcp_test_has_bootloader = false;

    /* As for RESET: the response, then the end of the session, then the drain */
    ASSERT_EQ(drains + 1, nfcp_test_drains);
    snprintf(expected, sizeof(expected), "%s 7d 7e", nfcp_test_example("E57")->frame);
    CHECK_CALL(nfcp_test_compare(expected, nfcp_test_sent, nfcp_test_sent_len));
    ASSERT(!nfcp_cls_mgmt_has_session(&nfcp_test_nfcp));
    CHECK_CALL(nfcp_test_file_stat("/ext/b.bin", NFCP_CLS_FILE_TYPE_FILE, 0, 3));
    PASS();
}

/*
 * The stored reply of section 5.7, on the files of /ext, with whole packets as the task of the instance handles them.
 * A test changes the disk behind the back of the handlers, so a request that executes twice shows.
 */

/* A frame of nfcp_test_deliver(), to compare the next one with */
static uint8_t nfcp_test_kept[NFCP_PACKET_BUFFER_SIZE];
static int nfcp_test_kept_len;

/**
 * Handles a packet, and leaves what it sends, framed, in nfcp_test_sent
 */
static void nfcp_test_deliver(
    const uint8_t *packet,
    int len)
{
    memcpy(nfcp_test_link->rx_buffer, packet, (size_t) len);
    nfcp_test_sent_len = 0;
    nfcp_handle_packet(nfcp_test_link, len);
}

/**
 * Handles a request of FILE with sequence number seq_nr, and checks that the response is a status alone
 */
static enum greatest_test_res nfcp_test_deliver_file(
    uint8_t op,
    uint8_t seq_nr,
    const void *payload,
    int payload_len,
    nfcp_status_t status)
{
    const uint8_t expected[] = {NFCP_CLS_FILE << 2 | 3, op, seq_nr, (uint8_t) status};
    uint8_t packet[NFCP_PACKET_BUFFER_SIZE];
    int len = nfcp_set_header(packet, NFCP_CLS_FILE, op, true, false, seq_nr);

    memcpy(&packet[len], payload, (size_t) payload_len);
    nfcp_test_deliver(packet, len + payload_len);
    ASSERT_EQ((int) sizeof(expected), nfcp_frame_decode(nfcp_test_sent, nfcp_test_sent_len));
    ASSERT_MEM_EQ(expected, nfcp_test_sent, sizeof(expected));
    PASS();
}

#define NFCP_TEST_STORED_DIR  "/ext/sr"
#define NFCP_TEST_STORED_FROM "/ext/sr/a"
#define NFCP_TEST_STORED_TO   "/ext/sr/b"

/* A text and its length, without the 0x00 at its end */
#define NFCP_TEST_TEXT(_text) _text, (int) sizeof(_text) - 1

/* Replaces no file */
#define NFCP_TEST_STORED_RENAME NFCP_TEST_TEXT("\0" NFCP_TEST_STORED_FROM "\0" NFCP_TEST_STORED_TO)

static enum greatest_test_res nfcp_test_stored_mkdir(
    uint8_t seq_nr,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_MKDIR, seq_nr, NFCP_TEST_TEXT(NFCP_TEST_STORED_DIR), status));
    PASS();
}

/**
 * Creates an empty file without NFCP
 */
static enum greatest_test_res nfcp_test_stored_create(
    const char *path)
{
    FIL fil;

    ASSERT_EQ(FR_OK, f_open(&fil, path, FA_WRITE | FA_CREATE_NEW));
    ASSERT_EQ(FR_OK, f_close(&fil));
    PASS();
}

/* RENAME, REMOVE and MKDIR act once; with a new sequence number they are executed */
TEST nfcp_test_stored_file(
    void)
{
    FILINFO info;

    CHECK_CALL(nfcp_test_stored_mkdir(1, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_stored_mkdir(1, NFCP_STATUS_OK));
    ASSERT_EQ(FR_OK, f_unlink(NFCP_TEST_STORED_DIR));
    CHECK_CALL(nfcp_test_stored_mkdir(1, NFCP_STATUS_OK));
    ASSERT_EQ(FR_NO_FILE, f_stat(NFCP_TEST_STORED_DIR, &info));
    CHECK_CALL(nfcp_test_stored_mkdir(2, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_stored_mkdir(3, NFCP_STATUS_EXISTS));
    /* The stored reply is also that of a failure */
    ASSERT_EQ(FR_OK, f_unlink(NFCP_TEST_STORED_DIR));
    CHECK_CALL(nfcp_test_stored_mkdir(3, NFCP_STATUS_EXISTS));
    CHECK_CALL(nfcp_test_stored_mkdir(4, NFCP_STATUS_OK));

    CHECK_CALL(nfcp_test_stored_create(NFCP_TEST_STORED_FROM));
    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_RENAME, 5, NFCP_TEST_STORED_RENAME, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_RENAME, 5, NFCP_TEST_STORED_RENAME, NFCP_STATUS_OK));
    ASSERT_EQ(FR_NO_FILE, f_stat(NFCP_TEST_STORED_FROM, &info));
    ASSERT_EQ(FR_OK, f_stat(NFCP_TEST_STORED_TO, &info));
    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_RENAME, 6, NFCP_TEST_STORED_RENAME, NFCP_STATUS_NOT_FOUND));

    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_REMOVE, 7, NFCP_TEST_TEXT(NFCP_TEST_STORED_TO), NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_stored_create(NFCP_TEST_STORED_TO));
    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_REMOVE, 7, NFCP_TEST_TEXT(NFCP_TEST_STORED_TO), NFCP_STATUS_OK));
    ASSERT_EQ(FR_OK, f_stat(NFCP_TEST_STORED_TO, &info));
    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_REMOVE, 8, NFCP_TEST_TEXT(NFCP_TEST_STORED_TO), NFCP_STATUS_OK));
    CHECK_CALL(
        nfcp_test_deliver_file(NFCP_CLS_FILE_OP_REMOVE, 9, NFCP_TEST_TEXT(NFCP_TEST_STORED_TO), NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(
        nfcp_test_deliver_file(NFCP_CLS_FILE_OP_REMOVE, 10, NFCP_TEST_TEXT(NFCP_TEST_STORED_DIR), NFCP_STATUS_OK));
    PASS();
}

/* Only the previous request counts: a call between, also a rejected one or one without a reply, and a reset clear it */
TEST nfcp_test_stored_cleared(
    void)
{
    static const char *const between[] = {
        /* STAT of /ext */
        "0a 00 40 2f 65 78 74",
        /* An unknown class, and an unknown operation */
        "fe 00 41",
        "0a 3f 42",
        /* SESSION_ID of 1 byte, which gets no reply */
        "02 00 43 01",
    };
    uint8_t packet[NFCP_PACKET_BUFFER_SIZE];
    uint8_t seq_nr = 1;
    size_t i;

    CHECK_CALL(nfcp_test_stored_mkdir(seq_nr, NFCP_STATUS_OK));
    for (i = 0; i < sizeof(between) / sizeof(between[0]); i++) {
        nfcp_test_deliver(packet, nfcp_test_hex(packet, between[i]));
        CHECK_CALL(nfcp_test_stored_mkdir(seq_nr, NFCP_STATUS_EXISTS));
        ASSERT_EQ(FR_OK, f_unlink(NFCP_TEST_STORED_DIR));
        CHECK_CALL(nfcp_test_stored_mkdir(++seq_nr, NFCP_STATUS_OK));
    }
    /* As the task does when the session times out */
    nfcp_reset(nfcp_test_link);
    CHECK_CALL(nfcp_test_stored_mkdir(seq_nr, NFCP_STATUS_EXISTS));

    /* A rejected call is rejected again, and a call without a reply gets none again */
    nfcp_test_deliver(packet, nfcp_test_hex(packet, "fe 00 41"));
    nfcp_test_deliver(packet, nfcp_test_hex(packet, "fe 00 41"));
    ASSERT_EQ(5, nfcp_frame_decode(nfcp_test_sent, nfcp_test_sent_len));
    ASSERT_MEM_EQ("\x00\x02\xfe\x00\x41", nfcp_test_sent, 5);
    nfcp_test_deliver(packet, nfcp_test_hex(packet, "02 00 43 01"));
    nfcp_test_deliver(packet, nfcp_test_hex(packet, "02 00 43 01"));
    ASSERT_EQ(0, nfcp_test_sent_len);

    ASSERT_EQ(FR_OK, f_unlink(NFCP_TEST_STORED_DIR));
    PASS();
}

/* Information packets, of the host and of the device, are no requests */
TEST nfcp_test_stored_information(
    void)
{
    uint8_t packet[NFCP_PACKET_BUFFER_SIZE];
    int i;

    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_stored_mkdir(1, NFCP_STATUS_OK));

    /* LOG_MESSAGE, which the device ignores, and GET_INFO of CAP, which it rejects */
    nfcp_test_deliver(packet, nfcp_test_hex(packet, "00 01 00"));
    ASSERT_EQ(0, nfcp_test_sent_len);
    CHECK_CALL(nfcp_test_stored_mkdir(1, NFCP_STATUS_OK));
    nfcp_test_deliver(packet, nfcp_test_hex(packet, "04 00"));
    ASSERT(nfcp_test_sent_len > 0);
    CHECK_CALL(nfcp_test_stored_mkdir(1, NFCP_STATUS_OK));

    /* A log message that the log task sends through the same buffer */
    nfcp_test_sent_len = 0;
    log_println("stored");
    for (i = 0; i < 1000 && nfcp_test_sent_len == 0; i++) {
        rtos_delay(1);
    }
    rtos_delay(5);
    ASSERT(nfcp_frame_decode(nfcp_test_sent, nfcp_test_sent_len) > 0);
    ASSERT_MEM_EQ("\x00\x01\x00", nfcp_test_sent, 3);
    CHECK_CALL(nfcp_test_stored_mkdir(1, NFCP_STATUS_OK));

    ASSERT_EQ(FR_OK, f_unlink(NFCP_TEST_STORED_DIR));
    CHECK_CALL(nfcp_test_session(0));
    PASS();
}

/**
 * Handles SESSION_ID; checks for the abort sequence before the response, and the length of the session information
 */
static enum greatest_test_res nfcp_test_stored_session(
    uint8_t seq_nr,
    uint32_t id,
    bool aborted,
    int info_len)
{
    const uint8_t expected[] = {NFCP_CLS_MGMT << 2 | 3, NFCP_CLS_MGMT_OP_SESSION_ID, seq_nr};
    const int start = aborted ? 2 : 0;
    uint8_t packet[NFCP_PACKET_BUFFER_SIZE];

    nfcp_test_deliver(packet, nfcp_test_session_req(packet, seq_nr, id));
    ASSERT_GT(nfcp_test_sent_len, start);
    ASSERT_MEM_EQ("\x7d\x7e", nfcp_test_sent, (size_t) start);
    nfcp_test_kept_len = nfcp_test_sent_len - start;
    memcpy(nfcp_test_kept, &nfcp_test_sent[start], (size_t) nfcp_test_kept_len);
    ASSERT_EQ((int) sizeof(expected) + info_len, nfcp_frame_decode(&nfcp_test_sent[start], nfcp_test_kept_len));
    ASSERT_MEM_EQ(expected, &nfcp_test_sent[start], sizeof(expected));
    ASSERT_EQ(id != 0, nfcp_cls_mgmt_has_session(nfcp_test_link));
    PASS();
}

#define NFCP_TEST_SESSION_INFO_LEN (NFCP_CLS_MGMT_PKT_SESSION_INFO_LEN + NFCP_IDENTITY_LEN)

TEST nfcp_test_stored_session_id(
    void)
{
    uint8_t opened[NFCP_PACKET_BUFFER_SIZE];
    int opened_len;
    rtos_tick_t left;

    CHECK_CALL(nfcp_test_stored_session(1, 0x1234abcd, true, NFCP_TEST_SESSION_INFO_LEN));
    memcpy(opened, nfcp_test_kept, (size_t) nfcp_test_kept_len);
    opened_len = nfcp_test_kept_len;

    /* The repeated opening gets the same bytes and restarts the timeout, which has run out here, without an abort */
    nfcp_test_link->session_end_time = rtos_tick_count();
    CHECK_CALL(nfcp_test_stored_session(1, 0x1234abcd, false, NFCP_TEST_SESSION_INFO_LEN));
    ASSERT_EQ(opened_len, nfcp_test_kept_len);
    ASSERT_MEM_EQ(opened, nfcp_test_kept, (size_t) opened_len);
    left = nfcp_test_link->session_end_time - rtos_tick_count();
    ASSERT(left > rtos_ms_to_ticks(4000) && left <= rtos_ms_to_ticks(5000));

    /* A refresh, repeated too; after it, the bytes of the opening are a refresh */
    CHECK_CALL(nfcp_test_stored_session(2, 0x1234abcd, false, 0));
    nfcp_test_link->session_end_time = rtos_tick_count();
    CHECK_CALL(nfcp_test_stored_session(2, 0x1234abcd, false, 0));
    left = nfcp_test_link->session_end_time - rtos_tick_count();
    ASSERT(left > rtos_ms_to_ticks(4000) && left <= rtos_ms_to_ticks(5000));
    CHECK_CALL(nfcp_test_stored_session(1, 0x1234abcd, false, 0));

    /* A new session and the end of a session clear the reply of the one before */
    CHECK_CALL(nfcp_test_stored_mkdir(3, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_stored_session(4, 0x5678abcd, true, NFCP_TEST_SESSION_INFO_LEN));
    CHECK_CALL(nfcp_test_stored_mkdir(3, NFCP_STATUS_EXISTS));
    CHECK_CALL(nfcp_test_stored_session(5, 0, true, 0));
    CHECK_CALL(nfcp_test_stored_session(5, 0, false, 0));
    CHECK_CALL(nfcp_test_stored_mkdir(3, NFCP_STATUS_EXISTS));
    ASSERT_EQ(FR_OK, f_unlink(NFCP_TEST_STORED_DIR));
    PASS();
}

/**
 * Handles a WRITE of len bytes at offset 0
 */
static enum greatest_test_res nfcp_test_stored_write(
    uint8_t seq_nr,
    int len,
    nfcp_status_t status)
{
    uint8_t payload[NFCP_PACKET_BUFFER_SIZE];

    nfcp_test_u32(payload, 0);
    nfcp_test_u32(&payload[4], nfcp_test_crc32(nfcp_test_big, (size_t) len));
    memcpy(&payload[8], nfcp_test_big, (size_t) len);
    CHECK_CALL(nfcp_test_deliver_file(NFCP_CLS_FILE_OP_WRITE, seq_nr, payload, 8 + len, status));
    PASS();
}

/*
 * A request of the maximum packet size is executed and stored; one above it is dropped, and leaves the stored reply.
 * A WRITE that executes gets BUSY in a load.
 */
TEST nfcp_test_stored_size(
    void)
{
    const int chunk = NFCP_MAX_PACKET_LENGTH - 11;
    uint8_t packet[NFCP_PACKET_BUFFER_SIZE];
    FILINFO info;
    int len;

    CHECK_CALL(nfcp_test_session(0x1234abcd));
    CHECK_CALL(nfcp_test_file_open(NFCP_CLS_FILE_MODE_WRITE, "/ext/sr.bin", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_stored_write(1, chunk, NFCP_STATUS_OK));

    len = nfcp_set_header(packet, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_WRITE, true, false, 2);
    nfcp_test_u32(&packet[len], 0);
    nfcp_test_u32(&packet[len + 4], nfcp_test_crc32(nfcp_test_big, (size_t) chunk + 1));
    memcpy(&packet[len + 8], nfcp_test_big, (size_t) chunk + 1);
    nfcp_test_deliver(packet, NFCP_MAX_PACKET_LENGTH + 1);
    ASSERT_EQ(0, nfcp_test_sent_len);

    nfcp_test_load();
    CHECK_CALL(nfcp_test_stored_write(1, chunk, NFCP_STATUS_OK));
    identity_load_complete();
    CHECK_CALL(nfcp_test_session(0));
    ASSERT_EQ(FR_OK, f_stat("/ext/sr.bin", &info));
    ASSERT_EQ((FSIZE_t) chunk, info.fsize);
    ASSERT_EQ(FR_OK, f_unlink("/ext/sr.bin"));
    PASS();
}

/*
 * PARAM, on parameters of `var` lines that the loader reads from /ext/var.nfnet, after the tests of FILE: /ext is
 * formatted, and no file is open
 */

#define NFCP_TEST_VAR_PATH "/ext/var.nfnet"

/* The example of section 7.6 */
#define NFCP_TEST_VAR_SPEC "var kp float 1.5\nvar count int 3 0 10\nvar armed bool false\n"

/* Every type, with and without a range */
#define NFCP_TEST_VAR_ALL NFCP_TEST_VAR_SPEC "var gain float 0.5 -1 2\nvar n int -4\n"

/* Bit patterns of float values */
#define NFCP_TEST_F_0_5   0x3f000000u
#define NFCP_TEST_F_1_5   0x3fc00000u
#define NFCP_TEST_F_2     0x40000000u
#define NFCP_TEST_F_3     0x40400000u
#define NFCP_TEST_F_M1    0xbf800000u
#define NFCP_TEST_F_INF   0x7f800000u
#define NFCP_TEST_F_M_INF 0xff800000u
#define NFCP_TEST_F_NAN   0x7fc00000u

typedef struct {
    const char *name;
    uint8_t type;
    uint32_t value;
    uint32_t min;
    uint32_t max;
} nfcp_test_param_t;

/* The parameters of NFCP_TEST_VAR_ALL in `var` line order, with their current values */
static nfcp_test_param_t nfcp_test_params[] = {
    {"kp", LK_TYPE_FLOAT, NFCP_TEST_F_1_5, NFCP_TEST_F_M_INF, NFCP_TEST_F_INF},
    {"count", LK_TYPE_INT, 3, 0, 10},
    {"armed", LK_TYPE_BOOL, 0, 0, 1},
    {"gain", LK_TYPE_FLOAT, NFCP_TEST_F_0_5, NFCP_TEST_F_M1, NFCP_TEST_F_2},
    {"n", LK_TYPE_INT, (uint32_t) -4, 0x80000000u, 0x7fffffffu},
};

#define NFCP_TEST_PARAM_COUNT ((uint16_t) (sizeof(nfcp_test_params) / sizeof(nfcp_test_params[0])))

/**
 * Writes text to NFCP_TEST_VAR_PATH and loads it as the configuration, from a new set of parameters
 */
static enum greatest_test_res nfcp_test_cfg_load(
    const char *text,
    int rc)
{
    FIL fil;
    UINT written;

    ASSERT_EQ(FR_OK, f_open(&fil, NFCP_TEST_VAR_PATH, FA_WRITE | FA_CREATE_ALWAYS));
    ASSERT_EQ(FR_OK, f_write(&fil, text, (UINT) strlen(text), &written));
    ASSERT_EQ(FR_OK, f_close(&fil));
    lk_init();
    param_init();
    identity_init();
    ASSERT_EQ(rc, cf_init(NFCP_TEST_VAR_PATH));
    PASS();
}

/**
 * Loads text as the lines of a stage, from line 2 of the file on
 */
static enum greatest_test_res nfcp_test_var_load(
    const char *text,
    int rc)
{
    char stage[256];
    int len;

    len = snprintf(stage, sizeof(stage), "begin var 0.1\n%send var\n", text);
    ASSERT(len > 0 && len < (int) sizeof(stage));
    return nfcp_test_cfg_load(stage, rc);
}

static enum greatest_test_res nfcp_test_param(
    uint8_t op,
    const void *fixed,
    int fixed_len,
    const void *tail,
    int tail_len,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_request(NFCP_CLS_PARAM, op, fixed, fixed_len, tail, tail_len, status));
    PASS();
}

/**
 * GET_DIGEST; checks the count, the change count and the digest, as hex digits
 */
static enum greatest_test_res nfcp_test_param_digest(
    uint16_t count,
    uint32_t changes,
    const char *digest)
{
    uint8_t expected[SHA256_SIZE];

    nfcp_test_hex(expected, digest);
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_GET_DIGEST, "", 0, "", 0, NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_PARAM_PKT_DIGEST_RESP_LEN, nfcp_test_resp_len);
    ASSERT_EQ(count, NFCP_TEST_RESP_U8(1) << 8 | NFCP_TEST_RESP_U8(2));
    ASSERT_EQ(changes, NFCP_TEST_RESP_U32(3));
    ASSERT_MEM_EQ(expected, &NFCP_TEST_RESP_U8(7), SHA256_SIZE);
    PASS();
}

/**
 * Writes the hex digits of the parameter digest of nfcp_test_params, computed from the table, sorted here
 */
static void nfcp_test_params_digest(
    char hex[2 * SHA256_SIZE + 1])
{
    const nfcp_test_param_t *sorted[NFCP_TEST_PARAM_COUNT];
    const nfcp_test_param_t *swap;
    uint8_t digest[SHA256_SIZE];
    uint8_t tail[6];
    sha256_t ctx;
    int i;
    int j;

    for (i = 0; i < NFCP_TEST_PARAM_COUNT; i++) {
        sorted[i] = &nfcp_test_params[i];
        for (j = i; j > 0 && strcmp(sorted[j - 1]->name, sorted[j]->name) > 0; j--) {
            swap = sorted[j - 1];
            sorted[j - 1] = sorted[j];
            sorted[j] = swap;
        }
    }
    sha256_init(&ctx);
    for (i = 0; i < NFCP_TEST_PARAM_COUNT; i++) {
        tail[0] = 0x00;
        tail[1] = sorted[i]->type;
        nfcp_test_u32(&tail[2], sorted[i]->value);
        sha256_update(&ctx, sorted[i]->name, (uint32_t) strlen(sorted[i]->name));
        sha256_update(&ctx, tail, sizeof(tail));
    }
    sha256_final(&ctx, digest);
    for (i = 0; i < SHA256_SIZE; i++) {
        snprintf(&hex[2 * i], 3, "%02x", digest[i]);
    }
}

/**
 * GET of a name; for OK, checks type and value against the parameter of the table, test
 */
static enum greatest_test_res nfcp_test_param_get(
    const char *name,
    int name_len,
    const nfcp_test_param_t *test,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_GET, "", 0, name, name_len, status));
    if (status == NFCP_STATUS_OK) {
        ASSERT_EQ(NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_PARAM_PKT_VALUE_RESP_LEN, nfcp_test_resp_len);
        ASSERT_EQ(test->type, NFCP_TEST_RESP_U8(1));
        ASSERT_EQ_FMT(test->value, NFCP_TEST_RESP_U32(2), "0x%08x");
    }
    PASS();
}

/**
 * SET of the parameter of the table at index; an accepted SET updates the table, and its response carries the value
 */
static enum greatest_test_res nfcp_test_param_set(
    int index,
    uint8_t type,
    uint32_t value,
    nfcp_status_t status)
{
    nfcp_test_param_t *test = &nfcp_test_params[index];
    uint8_t fixed[5];

    fixed[0] = type;
    nfcp_test_u32(&fixed[1], value);
    CHECK_CALL(
        nfcp_test_param(NFCP_CLS_PARAM_OP_SET, fixed, sizeof(fixed), test->name, (int) strlen(test->name), status));
    if (status == NFCP_STATUS_OK) {
        test->value = value;
        ASSERT_EQ(NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_PARAM_PKT_VALUE_RESP_LEN, nfcp_test_resp_len);
        ASSERT_EQ(test->type, NFCP_TEST_RESP_U8(1));
        ASSERT_EQ_FMT(value, NFCP_TEST_RESP_U32(2), "0x%08x");
    }
    /* The value of the table, after the write or unchanged */
    CHECK_CALL(nfcp_test_param_get(test->name, (int) strlen(test->name), test, NFCP_STATUS_OK));
    PASS();
}

/* The input of the example of section 7.6 gives its digest */
TEST nfcp_test_param_spec_input(
    void)
{
    uint8_t input[64];
    uint8_t digest[SHA256_SIZE];
    uint8_t expected[SHA256_SIZE];
    int len = nfcp_test_hex(
        input,
        "61 72 6d 65 64 00 02 00 00 00 00\n"
        "63 6f 75 6e 74 00 03 00 00 00 03\n"
        "6b 70 00 01 3f c0 00 00");
    sha256_t ctx;

    sha256_init(&ctx);
    sha256_update(&ctx, input, (uint32_t) len);
    sha256_final(&ctx, digest);
    nfcp_test_hex(expected, NFCP_TEST_PARAM_DIGEST_SPEC);
    ASSERT_MEM_EQ(expected, digest, SHA256_SIZE);
    PASS();
}

/* While loading, the set is not final: every operation gets BUSY */
TEST nfcp_test_param_loading(
    void)
{
    param_init();
    identity_init();
    CHECK_CALL(nfcp_test_handle_hex("16 00 40", "17 00 40 06"));
    CHECK_CALL(nfcp_test_handle_hex("16 01 41 00 00", "17 01 41 06"));
    CHECK_CALL(nfcp_test_handle_hex("16 02 42 6b 70", "17 02 42 06"));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E27")->packet, "17 03 0e 06"));
    PASS();
}

TEST nfcp_test_param_none(
    void)
{
    CHECK_CALL(nfcp_test_var_load("# No parameters\n", 0));
    CHECK_CALL(nfcp_test_param_digest(0, 0, NFCP_TEST_PARAM_DIGEST_NONE));
    CHECK_CALL(nfcp_test_handle_hex("16 01 43 00 00", "17 01 43 02"));
    PASS();
}

typedef struct {
    const char *name;
    const char *line;
} nfcp_test_var_name_t;

static const nfcp_test_var_name_t nfcp_test_var_names[] = {
    {"long", "var aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa int 1\n"},
    {"del", "var a\x7f int 1\n"},
    {"utf8", "var \xc3\xa4 int 1\n"},
    {"control", "var a\x01 int 1\n"},
};

/* A rejected name stops the load; the set of the lines before is fixed, and PARAM serves it */
TEST nfcp_test_param_bad_name(
    const nfcp_test_var_name_t *test)
{
    char text[128];
    uint32_t line;

    snprintf(text, sizeof(text), "var ok int 1\n%s", test->line);
    CHECK_CALL(nfcp_test_var_load(text, -1));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Bad var name", identity_get_load_reason());
    ASSERT_STR_EQ(NFCP_TEST_VAR_PATH, identity_get_load_path(&line));
    ASSERT_EQ(3, line);
    ASSERT_EQ(1, param_get_count());
    CHECK_CALL(nfcp_test_handle_hex("16 02 44 6f 6b", "17 02 44 00 03 00 00 00 01"));
    PASS();
}

TEST nfcp_test_param_long_name(
    void)
{
    const char *name = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    char text[128];
    nfcp_test_param_t test = {name, LK_TYPE_INT, 5, 0x80000000u, 0x7fffffffu};

    ASSERT_EQ(PARAM_NAME_MAX, strlen(name));
    snprintf(text, sizeof(text), "var %s int 5\n", name);
    CHECK_CALL(nfcp_test_var_load(text, 0));
    CHECK_CALL(nfcp_test_param_get(name, PARAM_NAME_MAX, &test, NFCP_STATUS_OK));
    /* LIST sends the whole name */
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_LIST, "\0\0", 2, "", 0, NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_PARAM_PKT_LIST_RESP_LEN + PARAM_NAME_MAX, nfcp_test_resp_len);
    ASSERT_MEM_EQ(name, &NFCP_TEST_RESP_U8(NFCP_CLS_PARAM_PKT_LIST_RESP_LEN), PARAM_NAME_MAX);
    PASS();
}

/* The example of section 7.6, then E27 to E30 on the handlers */
TEST nfcp_test_param_spec(
    void)
{
    CHECK_CALL(nfcp_test_var_load(NFCP_TEST_VAR_SPEC, 0));
    CHECK_CALL(nfcp_test_param_digest(3, 0, NFCP_TEST_PARAM_DIGEST_SPEC));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E27")->packet, nfcp_test_example("E28")->packet));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E29")->packet, nfcp_test_example("E30")->packet));
    /* E27 wrote the current value: it counts, and leaves the digest */
    CHECK_CALL(nfcp_test_param_digest(3, 1, NFCP_TEST_PARAM_DIGEST_SPEC));
    PASS();
}

/* The identity block of SESSION_ID and GET_IDENTITY carries the parameter digest, with flag bit 2 */
TEST nfcp_test_param_identity(
    void)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    uint8_t sent[NFCP_PACKET_BUFFER_SIZE];
    uint8_t expected[SHA256_SIZE];
    int sent_len;
    /* The identity block: after the header and the status byte, or after version and max_packet */
    const int state_block = NFCP_PKT_HDR_CALL_LEN + 1;
    const int session_block = NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_MGMT_PKT_SESSION_INFO_LEN;

    nfcp_test_hex(expected, NFCP_TEST_PARAM_DIGEST_SPEC);
    CHECK_CALL(nfcp_test_var_load(NFCP_TEST_VAR_SPEC, 0));

    CHECK_CALL(nfcp_test_run((const uint8_t *) "\x12\x00\x45", 3, sent, &sent_len));
    ASSERT_EQ(state_block + NFCP_IDENTITY_LEN, sent_len);
    ASSERT(sent[state_block + 1] & NFCP_IDENTITY_FLAG_PARAM_DIGEST);
    ASSERT_MEM_EQ(expected, &sent[state_block + 77], SHA256_SIZE);

    /* A new session starts with the abort sequence, before the response */
    CHECK_CALL(nfcp_test_session(0));
    CHECK_CALL(nfcp_test_call(req, nfcp_test_session_req(req, ++nfcp_test_seq, 0x5a5a0001)));
    ASSERT_EQ(0x7d, nfcp_test_sent[0]);
    ASSERT_EQ(0x7e, nfcp_test_sent[1]);
    memcpy(sent, &nfcp_test_sent[2], (size_t) nfcp_test_sent_len - 2);
    sent_len = nfcp_frame_decode(sent, nfcp_test_sent_len - 2);
    ASSERT_EQ(session_block + NFCP_IDENTITY_LEN, sent_len);
    ASSERT(sent[session_block + 1] & NFCP_IDENTITY_FLAG_PARAM_DIGEST);
    ASSERT_MEM_EQ(expected, &sent[session_block + 77], SHA256_SIZE);
    CHECK_CALL(nfcp_test_session(0));
    PASS();
}

/**
 * LIST in `var` line order, then NOT_FOUND from the count on
 *
 * @verifies nffwmgt-ctl-4@1
 */
TEST nfcp_test_param_list(
    void)
{
    const nfcp_test_param_t *test;
    uint8_t index[2];
    uint16_t i;

    CHECK_CALL(nfcp_test_var_load(NFCP_TEST_VAR_ALL, 0));
    for (i = 0; i < NFCP_TEST_PARAM_COUNT; i++) {
        test = &nfcp_test_params[i];
        index[0] = (uint8_t) (i >> 8);
        index[1] = (uint8_t) i;
        CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_LIST, index, 2, "", 0, NFCP_STATUS_OK));
        ASSERT_EQ(
            NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_PARAM_PKT_LIST_RESP_LEN + (int) strlen(test->name), nfcp_test_resp_len);
        ASSERT_EQ(test->type, NFCP_TEST_RESP_U8(1));
        ASSERT_EQ_FMT(test->value, NFCP_TEST_RESP_U32(2), "0x%08x");
        ASSERT_EQ_FMT(test->min, NFCP_TEST_RESP_U32(6), "0x%08x");
        ASSERT_EQ_FMT(test->max, NFCP_TEST_RESP_U32(10), "0x%08x");
        ASSERT_MEM_EQ(test->name, &NFCP_TEST_RESP_U8(14), strlen(test->name));
    }
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_LIST, "\0\x05", 2, "", 0, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_LIST, "\xff\xff", 2, "", 0, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_LIST, "\0", 1, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_LIST, "\0\0\0", 3, "", 0, NFCP_STATUS_INVALID));
    PASS();
}

/* @verifies nffwmgt-ctl-4@1 */
TEST nfcp_test_param_get_all(
    void)
{
    char long_name[PARAM_NAME_MAX + 2];
    uint16_t i;

    for (i = 0; i < NFCP_TEST_PARAM_COUNT; i++) {
        CHECK_CALL(nfcp_test_param_get(
            nfcp_test_params[i].name, (int) strlen(nfcp_test_params[i].name), &nfcp_test_params[i], NFCP_STATUS_OK));
    }
    CHECK_CALL(nfcp_test_param_get("ki", 2, NULL, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_param_get("k", 1, NULL, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_param_get("kpp", 3, NULL, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_param_get("", 0, NULL, NFCP_STATUS_NOT_FOUND));
    /* A 0x00 in the name does not end it */
    CHECK_CALL(nfcp_test_param_get("kp\0x", 4, NULL, NFCP_STATUS_NOT_FOUND));
    memset(long_name, 'k', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    CHECK_CALL(nfcp_test_param_get(long_name, PARAM_NAME_MAX + 1, NULL, NFCP_STATUS_NOT_FOUND));
    PASS();
}

/**
 * Each SET, accepted or not; only an accepted one counts, and the digest follows the values
 *
 * @verifies nffwplt-par-1@1
 * @verifies nffwplt-par-2@1
 * @verifies nffwmgt-ctl-4@1
 */
TEST nfcp_test_param_set_all(
    void)
{
    char digest[2 * SHA256_SIZE + 1];
    uint8_t fixed[5] = {LK_TYPE_INT, 0, 0, 0, 1};
    uint32_t changes = param_get_change_count();

    nfcp_test_params_digest(digest);
    CHECK_CALL(nfcp_test_param_digest(NFCP_TEST_PARAM_COUNT, changes, digest));

    /* Accepted, each type, the limits of the range included */
    CHECK_CALL(nfcp_test_param_set(0, LK_TYPE_FLOAT, NFCP_TEST_F_M1, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(0, LK_TYPE_FLOAT, NFCP_TEST_F_INF, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_INT, 10, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_INT, 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(2, LK_TYPE_BOOL, 1, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(3, LK_TYPE_FLOAT, NFCP_TEST_F_2, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(3, LK_TYPE_FLOAT, NFCP_TEST_F_M1, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(4, LK_TYPE_INT, 0x80000000u, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(4, LK_TYPE_INT, 0x7fffffffu, NFCP_STATUS_OK));
    changes += 9;
    nfcp_test_params_digest(digest);
    CHECK_CALL(nfcp_test_param_digest(NFCP_TEST_PARAM_COUNT, changes, digest));

    /* TYPE: another type, none, or no type at all */
    CHECK_CALL(nfcp_test_param_set(0, LK_TYPE_INT, 1, NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_FLOAT, NFCP_TEST_F_1_5, NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_test_param_set(2, LK_TYPE_INT, 1, NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_NULL, 1, NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_test_param_set(1, 7, 1, NFCP_STATUS_TYPE));
    /* RANGE: outside the range, or NaN */
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_INT, 11, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_INT, (uint32_t) -1, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_test_param_set(3, LK_TYPE_FLOAT, NFCP_TEST_F_3, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_test_param_set(3, LK_TYPE_FLOAT, NFCP_TEST_F_NAN, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_test_param_set(0, LK_TYPE_FLOAT, NFCP_TEST_F_NAN, NFCP_STATUS_RANGE));
    /* INVALID: a bool other than 0 or 1, a payload shorter than type and value */
    CHECK_CALL(nfcp_test_param_set(2, LK_TYPE_BOOL, 2, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_param_set(2, LK_TYPE_BOOL, 0x100, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_SET, fixed, 4, "", 0, NFCP_STATUS_INVALID));
    /* NOT_FOUND: an unknown name, or none */
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_SET, fixed, 5, "ki", 2, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_SET, fixed, 5, "", 0, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_test_param_digest(NFCP_TEST_PARAM_COUNT, changes, digest));
    ASSERT_EQ(changes, param_get_change_count());

    /* A repeated SET counts again, and leaves the digest */
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_INT, 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_digest(NFCP_TEST_PARAM_COUNT, changes + 1, digest));
    /* GET_DIGEST takes no payload */
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_GET_DIGEST, "", 0, "x", 1, NFCP_STATUS_INVALID));
    PASS();
}

/* In order: each test loads the set of parameters it works on */
SUITE(nfcp_param)
{
    size_t i;

    RUN_TEST(nfcp_test_param_spec_input);
    RUN_TEST(nfcp_test_param_loading);
    RUN_TEST(nfcp_test_param_none);
    for (i = 0; i < sizeof(nfcp_test_var_names) / sizeof(nfcp_test_var_names[0]); i++) {
        greatest_set_test_suffix(nfcp_test_var_names[i].name);
        RUN_TEST1(nfcp_test_param_bad_name, &nfcp_test_var_names[i]);
    }
    RUN_TEST(nfcp_test_param_long_name);
    RUN_TEST(nfcp_test_param_spec);
    RUN_TEST(nfcp_test_param_identity);
    RUN_TEST(nfcp_test_param_list);
    RUN_TEST(nfcp_test_param_get_all);
    RUN_TEST(nfcp_test_param_set_all);
}

/**
 * Checks the requests while the prohibit-write input blocks: SET gets BLOCKED and RESET result 2, nothing else changes
 */
static enum greatest_test_res nfcp_test_blocked(
    void)
{
    uint32_t changes = param_get_change_count();
    int drains = nfcp_test_drains;
    uint8_t fixed[5] = {LK_TYPE_INT, 0, 0, 0, 1};

    CHECK_CALL(nfcp_test_session(0x1234abcd));
    /* The value and the change count stay; a malformed SET stays INVALID */
    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_INT, 5, NFCP_STATUS_BLOCKED));
    CHECK_CALL(nfcp_test_param_set(2, LK_TYPE_BOOL, 0, NFCP_STATUS_BLOCKED));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_SET, fixed, 5, "ki", 2, NFCP_STATUS_BLOCKED));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_SET, fixed, 4, "", 0, NFCP_STATUS_INVALID));
    ASSERT_EQ(changes, param_get_change_count());

    /* RESET keeps the session, and does not drain for a restart */
    CHECK_CALL(nfcp_test_handle_hex("02 04 12", "03 04 12 02"));
    ASSERT(nfcp_cls_mgmt_has_session(&nfcp_test_nfcp));
    ASSERT_EQ(drains, nfcp_test_drains);

    /* The reads of PARAM and all of FILE stay open */
    CHECK_CALL(nfcp_test_param_get(
        nfcp_test_params[1].name, (int) strlen(nfcp_test_params[1].name), &nfcp_test_params[1], NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_LIST, "\0\0", 2, "", 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param(NFCP_CLS_PARAM_OP_GET_DIGEST, "", 0, "", 0, NFCP_STATUS_OK));
    CHECK_CALL(
        nfcp_test_file_get("/int/boot.nfnet", (const uint8_t *) nfcp_test_boot_cfg, sizeof(nfcp_test_boot_cfg) - 1));
    CHECK_CALL(nfcp_test_file_put("/ext/blocked.bin", (const uint8_t *) "abc", 3));
    CHECK_CALL(nfcp_test_file_get("/ext/blocked.bin", (const uint8_t *) "abc", 3));

    /* Without a session, RESET answers 1 */
    CHECK_CALL(nfcp_test_session(0));
    CHECK_CALL(nfcp_test_handle_hex(nfcp_test_example("E31")->packet, nfcp_test_example("E33")->packet));
    PASS();
}

/* @verifies nffwmgt-ctl-3@2 */
TEST nfcp_test_prohibit_write_true(
    void)
{
    nfcp_test_prohibit_write = true;
    CHECK_CALL(nfcp_test_blocked());
    nfcp_test_prohibit_write = false;
    PASS();
}

/**
 * A link to a module output that has not resolved blocks as true does
 *
 * @verifies nffwmgt-ctl-3@2
 */
TEST nfcp_test_prohibit_write_unresolved(
    void)
{
    nfcp_test_nfcp.prohibit_write = NULL;
    CHECK_CALL(nfcp_test_blocked());
    nfcp_test_nfcp.prohibit_write = &nfcp_test_prohibit_write;
    PASS();
}

/**
 * False again, after true: SET writes; RESET restarts, in nfcp_test_reset_session()
 *
 * @verifies nffwmgt-ctl-3@2
 */
TEST nfcp_test_prohibit_write_false(
    void)
{
    uint32_t changes = param_get_change_count();

    CHECK_CALL(nfcp_test_param_set(1, LK_TYPE_INT, 5, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_test_param_set(2, LK_TYPE_BOOL, 0, NFCP_STATUS_OK));
    ASSERT_EQ(changes + 2, param_get_change_count());
    PASS();
}

/* A port that refuses its configure; it has no other function */
static int nfcp_test_refuse(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    return -1;
}

static if_serial_t nfcp_test_refused = {.configure = nfcp_test_refuse};

/* The load goes on, and no task reads from the port */
TEST nfcp_test_configure_refused(
    void)
{
    md_arg_t args[2] = {
        [NFCP_ARG_SERIAL] = {.iface = test_if_handle(&nfcp_test_refused.header, PP_SERIAL)},
        [NFCP_ARG_PROHIBIT_WRITE] = {.name = "lock.out"},
    };
    identity_load_state_t state = identity_get_load_state();
    UBaseType_t tasks = uxTaskGetNumberOfTasks();

    ASSERT_EQ(0, nfcp_init(NULL, NULL, args, test_alloc(nfcp_storage_size)));
    ASSERT_EQ(tasks, uxTaskGetNumberOfTasks());
    ASSERT_EQ(state, identity_get_load_state());
    PASS();
}

/*
 * RESET after FILE and PARAM: the session path checks that the end of the session closes the open file, and the
 * tests of the prohibit-write input work on the parameters of the last test of PARAM
 */
SUITE(nfcp_mgmt_reset)
{
    RUN_TEST(nfcp_test_reset_no_session);
    RUN_TEST(nfcp_test_prohibit_write_true);
    RUN_TEST(nfcp_test_prohibit_write_unresolved);
    RUN_TEST(nfcp_test_prohibit_write_false);
    RUN_TEST(nfcp_test_reset_session);
    RUN_TEST(nfcp_test_bootloader_refused);
    RUN_TEST(nfcp_test_bootloader_session);
    RUN_TEST(nfcp_test_configure_refused);
}

/* A parameter of the first stage, and a schedule of a later one for the sources of the permits */
#define NFCP_TEST_ARMED_CFG(_sch) \
    "begin first 0.1\n"           \
    "var ki int 1\n"              \
    "end first\n"                 \
    "begin later 0.1\n"           \
    "var arm bool false\n"        \
    "sch " _sch " 0\n"            \
    "mod - sch_manual " _sch " 1000\n"

/**
 * Checks the requests of both links: with a permit, SET gets BLOCKED, RESET and BOOTLOADER get result 2
 */
static enum greatest_test_res nfcp_test_armed(
    bool blocked)
{
    nfcp_t *const links[] = {&nfcp_test_nfcp, &nfcp_test_nfcp_other};
    const uint8_t fixed[5] = {LK_TYPE_INT, 0, 0, 0, 5};
    char call[16];
    char reply[16];
    int i;
    int op;

    for (i = 0; i < 2; i++) {
        nfcp_test_link = links[i];
        CHECK_CALL(nfcp_test_session(0x1234abcd));
        CHECK_CALL(
            nfcp_test_param(NFCP_CLS_PARAM_OP_SET, fixed, 5, "ki", 2, blocked ? NFCP_STATUS_BLOCKED : NFCP_STATUS_OK));
        for (op = NFCP_CLS_MGMT_OP_RESET; blocked && op <= NFCP_CLS_MGMT_OP_BOOTLOADER; op++) {
            nfcp_test_seq++;
            snprintf(call, sizeof(call), "02 %02x %02x", op, nfcp_test_seq);
            snprintf(reply, sizeof(reply), "03 %02x %02x 02", op, nfcp_test_seq);
            CHECK_CALL(nfcp_test_handle_hex(call, reply));
        }
        CHECK_CALL(nfcp_test_session(0));
    }
    nfcp_test_link = &nfcp_test_nfcp;
    PASS();
}

/**
 * Returns the permit of an output, which the tests issue in place of its module
 */
static arming_permit_t *nfcp_test_permit(
    const char *name)
{
    lk_type_t type = LK_TYPE_NULL;
    const void *permit = lk_find(name, &type);

    return type == LK_TYPE_ARMING ? (arming_permit_t *) permit : NULL;
}

/**
 * Two permits of a later stage: one valid permit blocks both links, and blocks no longer once it has ended
 *
 * @verifies nffwmgt-ctl-3@2
 */
TEST nfcp_test_armed_permits(
    void)
{
    const uint64_t start_us = 1000000;
    arming_permit_t *a;
    arming_permit_t *b;

    model_time_set((model_time_t) {.us = start_us});
    CHECK_CALL(nfcp_test_cfg_load(
        NFCP_TEST_ARMED_CFG("armed_1") "mod a arming_from_bool armed_1 @arm\n"
                                       "mod b arming_from_bool armed_1 @arm\n"
                                       "mod - nfcp_armed a.out\n"
                                       "mod - nfcp_armed b.out\n"
                                       "end later\n",
        0));
    a = nfcp_test_permit("a.out");
    b = nfcp_test_permit("b.out");
    ASSERT(a != NULL && b != NULL);
    CHECK_CALL(nfcp_test_armed(false));

    arming_issue(a);
    CHECK_CALL(nfcp_test_armed(true));
    arming_issue(b);
    arming_revoke(a);
    CHECK_CALL(nfcp_test_armed(true));
    arming_revoke(b);
    CHECK_CALL(nfcp_test_armed(false));

    /* The source stops without a disarm */
    arming_issue(a);
    model_time_set((model_time_t) {.us = start_us + (ARMING_LIFETIME_MS - 1) * 1000});
    CHECK_CALL(nfcp_test_armed(true));
    model_time_set((model_time_t) {.us = start_us + ARMING_LIFETIME_MS * 1000});
    CHECK_CALL(nfcp_test_armed(false));
    PASS();
}

/**
 * A stage that stops before its links resolve leaves an instance without a permit, which blocks nothing
 *
 * @verifies nffwmgt-ctl-3@2
 */
TEST nfcp_test_armed_stage_stopped(
    void)
{
    arming_permit_t *permit;

    CHECK_CALL(nfcp_test_cfg_load(
        NFCP_TEST_ARMED_CFG("armed_2") "mod c arming_from_bool armed_2 @arm\n"
                                       "mod - nfcp_armed c.out\n"
                                       "mod - missing\n"
                                       "end later\n",
        -1));
    permit = nfcp_test_permit("c.out");
    ASSERT(permit != NULL);
    arming_issue(permit);
    CHECK_CALL(nfcp_test_armed(false));
    PASS();
}

/**
 * A stage that stops at another link leaves an instance with the permit of a module that never runs
 *
 * @verifies nffwmgt-ctl-3@2
 */
TEST nfcp_test_armed_link_missing(
    void)
{
    arming_permit_t *permit;

    CHECK_CALL(nfcp_test_cfg_load(
        NFCP_TEST_ARMED_CFG("armed_3") "mod d arming_from_bool armed_3 @arm\n"
                                       "mod - nfcp_armed d.out\n"
                                       "mod - arming_to_bool armed_3 missing.out\n"
                                       "end later\n",
        -1));
    CHECK_CALL(nfcp_test_armed(false));
    /* The instance has its permit */
    permit = nfcp_test_permit("d.out");
    ASSERT(permit != NULL);
    arming_issue(permit);
    CHECK_CALL(nfcp_test_armed(true));
    arming_revoke(permit);
    PASS();
}

/* The last suite: it replaces the configuration and stops the model time */
SUITE(nfcp_armed)
{
    model_time_simulate();
    nfcp_test_has_bootloader = true;
    RUN_TEST(nfcp_test_armed_permits);
    RUN_TEST(nfcp_test_armed_stage_stopped);
    RUN_TEST(nfcp_test_armed_link_missing);
}

/* In order: each test works on the files of the tests before */
SUITE(nfcp_file)
{
    size_t i;

    RUN_TEST(nfcp_test_file_format);
    RUN_TEST(nfcp_test_file_examples_int);
    RUN_TEST(nfcp_test_file_deploy);
    RUN_TEST(nfcp_test_file_checksum_ranges);
    RUN_TEST(nfcp_test_file_list_dirs);
    for (i = 0; i < sizeof(nfcp_test_paths) / sizeof(nfcp_test_paths[0]); i++) {
        greatest_set_test_suffix(nfcp_test_paths[i].name);
        RUN_TEST1(nfcp_test_file_stat_path, &nfcp_test_paths[i]);
    }
    RUN_TEST(nfcp_test_file_stat_entries);
    RUN_TEST(nfcp_test_file_errors);
    RUN_TEST(nfcp_test_file_read_only);
    RUN_TEST(nfcp_test_file_busy);
    RUN_TEST(nfcp_test_file_session);
    RUN_TEST(nfcp_test_file_export);
    RUN_TEST(nfcp_test_file_open_elsewhere);
}

SUITE(nfcp_stored_reply)
{
    RUN_TEST(nfcp_test_stored_file);
    RUN_TEST(nfcp_test_stored_cleared);
    RUN_TEST(nfcp_test_stored_information);
    RUN_TEST(nfcp_test_stored_session_id);
    RUN_TEST(nfcp_test_stored_size);
}

SUITE(nfcp_cap)
{
    RUN_TEST(nfcp_test_get_resource);
    RUN_TEST(nfcp_test_get_peripheral);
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
    /* A period source: the end of a stage in the tests of PARAM starts every schedule without one */
    sc_configure_source(sc_define("ctrl", 0), 0.001f);
    RUN_TEST(nfcp_test_get_schedule_e16);
    for (i = 0; i < sizeof(nfcp_test_schedule_status) / sizeof(nfcp_test_schedule_status[0]); i++) {
        greatest_set_test_suffix(nfcp_test_schedule_status[i].name);
        RUN_TEST1(nfcp_test_get_schedule_status, &nfcp_test_schedule_status[i]);
    }
    memset(long_name, 'n', sizeof(long_name) - 1);
    sc_configure_source(sc_define(long_name, 0), 0.001f);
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
    /* The configuration loader of the tests of PARAM logs */
    log_init();
    nfcp_test_nfcp.if_ser = IF_SERIAL(test_if_handle(&nfcp_test_serial.header, PP_SERIAL));
    nfcp_test_nfcp_other.if_ser = nfcp_test_nfcp.if_ser;
    RTOS_ASSERT(rtos_recursive_mutex_init(&nfcp_test_nfcp.tx_mutex) == 0);
    file_init();
    test_nfcp_init_class(&nfcp_test_nfcp, &nfcp_cls_mgmt, sizeof(nfcp_cls_mgmt_t));
    test_nfcp_init_class(&nfcp_test_nfcp, &nfcp_cls_file, sizeof(nfcp_cls_file_t));
    RTOS_ASSERT(rtos_recursive_mutex_init(&nfcp_test_nfcp_other.tx_mutex) == 0);
    test_nfcp_init_class(&nfcp_test_nfcp_other, &nfcp_cls_mgmt, sizeof(nfcp_cls_mgmt_t));
    test_nfcp_init_class(&nfcp_test_nfcp_other, &nfcp_cls_file, sizeof(nfcp_cls_file_t));
    test_nfcp_init_class(&nfcp_test_nfcp_other, &nfcp_cls_sim, sizeof(nfcp_cls_sim_t));
    test_nfcp_init_class(&nfcp_test_nfcp, &nfcp_cls_sim, sizeof(nfcp_cls_sim_t));

    RUN_SUITE(nfcp_crc);
    RUN_SUITE(nfcp_examples);
    RUN_SUITE(nfcp_drop);
    RUN_SUITE(nfcp_identity);
    RUN_SUITE(nfcp_state);
    RUN_SUITE(nfcp_cap);
    RUN_SUITE(nfcp_file);
    RUN_SUITE(nfcp_stored_reply);
    RUN_SUITE(nfcp_param);
    RUN_SUITE(nfcp_mgmt_reset);
    RUN_SUITE(nfcp_armed);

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
