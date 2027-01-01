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
 * Checks what NFCP does on a bad link and for a host that disappears (docs/nfcp-specification.md, sections 4.4, 5.6 and
 * 5.7): two instances with their real tasks, each on a serial port whose other end is the test. The classes act on a
 * disk, a monitor, a parameter and a simulation of a loaded configuration.
 */

#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_cls_cap.h"
#include "management/nfcp/nfcp_cls_file.h"
#include "management/nfcp/nfcp_cls_mgmt.h"
#include "management/nfcp/nfcp_cls_monitor.h"
#include "management/nfcp/nfcp_cls_param.h"
#include "management/nfcp/nfcp_cls_sim.h"
#include "management/nfcp/nfcp_cls_state.h"
#include "management/nfcp/nfcp_frame.h"
#include "management/nfcp/nfcp_md.h"
#include "core/disk_access.h"
#include "core/identity.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "integration/test/test_alloc.h"
#include "lib/crc32.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char nfcp_link_test_cfg[] = "begin link 0.1\n"
                                         "sch fast 1\n"
                                         "sch sim 2\n"
                                         "mod - sch_manual fast 8000\n"
                                         "mod - sch_sim sim 1000\n"
                                         "var block bool false\n"
                                         "var kp float 1.5\n"
                                         "mod in sim_in_f sim setpoint\n"
                                         "mod sw sim_in_b sim arm\n"
                                         "mod - monitor 1 384\n"
                                         "end link\n";

/* A text and its length, without the 0x00 at its end */
#define NFCP_LINK_TEST_TEXT(_text) _text, (int) sizeof(_text) - 1

/* The wait for a reply, much longer than a request takes, also on a busy computer */
#define NFCP_LINK_TEST_REPLY_MS 20000

/* Power of 2, above the bytes that a test sends at once */
#define NFCP_LINK_TEST_RX_SIZE 4096

/* The host's end of a link */
typedef struct {
    if_serial_t serial;
    uint8_t rx[NFCP_LINK_TEST_RX_SIZE];
    volatile uint32_t rx_written;
    volatile uint32_t rx_read;
    /* The most bytes that a read returns: 1 as a serial port that is read faster than it receives, or a USB packet */
    int rx_part;
    /* The last reply of the device, and the numbers of replies, of frames of MONITOR and of REACHED of SIM */
    uint8_t reply[NFCP_PACKET_BUFFER_SIZE];
    volatile int reply_len;
    volatile int replies;
    volatile int frames;
    volatile int reached;
    /* The last request, framed */
    uint8_t request[NFCP_PACKET_BUFFER_SIZE];
    int request_len;
    uint8_t seq_nr;
} nfcp_link_test_t;

static nfcp_link_test_t nfcp_link_test_a;
static nfcp_link_test_t nfcp_link_test_b;

static int nfcp_link_test_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    return 0;
}

static int nfcp_link_test_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    nfcp_link_test_t *link = (nfcp_link_test_t *) iface;
    uint8_t packet[NFCP_PACKET_BUFFER_SIZE];
    int len;

    memcpy(packet, buf, (size_t) bytes);
    len = nfcp_frame_decode(packet, bytes);
    if (len < NFCP_PKT_HDR_INFO_LEN) {
        /* The abort sequence */
        return bytes;
    }
    if ((packet[0] & 3) == 3) {
        memcpy(link->reply, packet, (size_t) len);
        link->reply_len = len;
        link->replies++;
    } else if (packet[0] == NFCP_CLS_MONITOR << 2) {
        link->frames++;
    } else if (packet[0] == NFCP_CLS_SIM << 2) {
        link->reached++;
    }
    return bytes;
}

static void nfcp_link_test_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
}

/* Ends a read at a frame boundary, as NFCP asks for */
static int nfcp_link_test_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    nfcp_link_test_t *link = (nfcp_link_test_t *) iface;
    rtos_tick_t start = rtos_tick_count();
    int len = 0;

    while (link->rx_read == link->rx_written) {
        if (rtos_tick_count() - start >= timeout) {
            return 0;
        }
        rtos_delay(1);
    }
    while (len < dst_size && len < link->rx_part && link->rx_read != link->rx_written) {
        dst[len] = link->rx[link->rx_read % NFCP_LINK_TEST_RX_SIZE];
        link->rx_read++;
        if (dst[len++] == 0x7e) {
            break;
        }
    }
    return len;
}

static void nfcp_link_test_send(
    nfcp_link_test_t *link,
    const uint8_t *bytes,
    int len)
{
    int i;

    for (i = 0; i < len; i++) {
        link->rx[(link->rx_written + (uint32_t) i) % NFCP_LINK_TEST_RX_SIZE] = bytes[i];
    }
    link->rx_written += (uint32_t) len;
}

/**
 * Frames a request with the next sequence number into link->request
 */
static void nfcp_link_test_prepare(
    nfcp_link_test_t *link,
    uint8_t cls,
    uint8_t op,
    const void *payload,
    int payload_len)
{
    int len = nfcp_set_header(link->request, cls, op, true, false, ++link->seq_nr);

    memcpy(&link->request[len], payload, (size_t) payload_len);
    link->request_len = nfcp_frame_encode(link->request, len + payload_len);
}

/**
 * Waits for the reply number count of a link
 */
static enum greatest_test_res nfcp_link_test_wait(
    nfcp_link_test_t *link,
    int count)
{
    rtos_tick_t start = rtos_tick_count();

    while (link->replies < count && rtos_tick_count() - start < rtos_ms_to_ticks(NFCP_LINK_TEST_REPLY_MS)) {
        rtos_delay(1);
    }
    ASSERT_EQ_FMTm("Replies", count, link->replies, "%d");
    PASS();
}

/**
 * Sends link->request, and waits for its reply
 */
static enum greatest_test_res nfcp_link_test_exchange(
    nfcp_link_test_t *link)
{
    int count = link->replies + 1;

    nfcp_link_test_send(link, link->request, link->request_len);
    CHECK_CALL(nfcp_link_test_wait(link, count));
    ASSERT_EQ(link->seq_nr, link->reply[2]);
    PASS();
}

/**
 * Sends a request of a class with a status byte, and checks the status
 */
static enum greatest_test_res nfcp_link_test_request(
    nfcp_link_test_t *link,
    uint8_t cls,
    uint8_t op,
    const void *payload,
    int payload_len,
    nfcp_status_t status)
{
    nfcp_link_test_prepare(link, cls, op, payload, payload_len);
    CHECK_CALL(nfcp_link_test_exchange(link));
    ASSERT_EQ_FMT((unsigned) status, (unsigned) link->reply[NFCP_PKT_HDR_CALL_LEN], "%u");
    PASS();
}

/**
 * Sends SESSION_ID; an opened session gets a reply with content, a refresh or an end an empty one
 */
static enum greatest_test_res nfcp_link_test_session(
    nfcp_link_test_t *link,
    uint8_t id,
    bool opened)
{
    const uint8_t payload[4] = {0, 0, 0, id};

    nfcp_link_test_prepare(link, NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_SESSION_ID, payload, sizeof(payload));
    CHECK_CALL(nfcp_link_test_exchange(link));
    ASSERT_EQ(opened, link->reply_len > NFCP_PKT_HDR_CALL_LEN);
    PASS();
}

/* The float 0x407d7e17, whose bytes all need stuffing but the first */
#define NFCP_LINK_TEST_SET_KP NFCP_LINK_TEST_TEXT("\x01\x40\x7d\x7e\x17kp")

/**
 * Checks kp by a request, which the device answers after everything sent before
 */
static enum greatest_test_res nfcp_link_test_kp(
    nfcp_link_test_t *link,
    const char *value)
{
    CHECK_CALL(
        nfcp_link_test_request(link, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_GET, NFCP_LINK_TEST_TEXT("kp"), NFCP_STATUS_OK));
    ASSERT_MEM_EQ(value, &link->reply[NFCP_PKT_HDR_CALL_LEN + 2], 4);
    PASS();
}

/**
 * Sends a damaged frame of SET of kp, then a request, and checks that the device answers only the request and that kp
 * keeps its value
 *
 * A frame has no start of its own (specification, section 3), so a frame after a lost boundary is a part of the damaged
 * one. The host then repeats its request, which is the next undamaged frame.
 */
static enum greatest_test_res nfcp_link_test_damaged(
    const uint8_t *frame,
    int len)
{
    nfcp_link_test_t *link = &nfcp_link_test_a;

    nfcp_link_test_send(link, frame, len);
    if (len > 0 && frame[len - 1] != 0x7e) {
        nfcp_link_test_prepare(link, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_GET, "kp", 2);
        nfcp_link_test_send(link, link->request, link->request_len);
    }
    CHECK_CALL(nfcp_link_test_kp(link, "\x3f\xc0\x00\x00"));
    PASS();
}

/* @verifies nffwmgt-nfcp-2@1 */
TEST nfcp_link_test_wrong_bit(
    void)
{
    nfcp_link_test_t *link = &nfcp_link_test_a;
    uint8_t frame[NFCP_PACKET_BUFFER_SIZE];
    int len;
    int i;

    nfcp_link_test_prepare(link, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, NFCP_LINK_TEST_SET_KP);
    len = link->request_len;
    memcpy(frame, link->request, (size_t) len);
    for (i = 0; i < 8 * len; i++) {
        frame[i / 8] ^= (uint8_t) (1u << (i % 8));
        CHECK_CALL(nfcp_link_test_damaged(frame, len));
        frame[i / 8] ^= (uint8_t) (1u << (i % 8));
    }
    PASS();
}

/**
 * Each byte missing alone, and each number of bytes missing at the start and before the boundary
 *
 * Without the boundary, the frame and the next one arrive as one frame.
 *
 * @verifies nffwmgt-nfcp-2@1
 */
TEST nfcp_link_test_missing_bytes(
    void)
{
    nfcp_link_test_t *link = &nfcp_link_test_a;
    uint8_t whole[NFCP_PACKET_BUFFER_SIZE];
    uint8_t frame[NFCP_PACKET_BUFFER_SIZE];
    int len;
    int i;

    nfcp_link_test_prepare(link, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, NFCP_LINK_TEST_SET_KP);
    len = link->request_len;
    memcpy(whole, link->request, (size_t) len);
    for (i = 0; i < len; i++) {
        memcpy(frame, whole, (size_t) i);
        memcpy(&frame[i], &whole[i + 1], (size_t) (len - i - 1));
        CHECK_CALL(nfcp_link_test_damaged(frame, len - 1));
    }
    for (i = 1; i < len; i++) {
        CHECK_CALL(nfcp_link_test_damaged(&whole[i], len - i));
        memcpy(frame, whole, (size_t) (i - 1));
        frame[i - 1] = 0x7e;
        CHECK_CALL(nfcp_link_test_damaged(frame, i));
    }
    PASS();
}

/**
 * 0x00 before a frame, as a break of the line gives. The frame is lost, and the next one acts. nfcp_test.c checks that
 * the CRC detects it: NFCP ignores such a packet also with a valid CRC.
 *
 * @verifies nffwmgt-nfcp-2@1
 */
TEST nfcp_link_test_zeros(
    void)
{
    enum {
        ZEROS = 16
    };
    nfcp_link_test_t *link = &nfcp_link_test_a;
    uint8_t frame[ZEROS + NFCP_PACKET_BUFFER_SIZE] = {0};
    int len;
    int n;

    nfcp_link_test_prepare(link, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, NFCP_LINK_TEST_SET_KP);
    len = link->request_len;
    memcpy(&frame[ZEROS], link->request, (size_t) len);
    for (n = 1; n <= ZEROS; n++) {
        CHECK_CALL(nfcp_link_test_damaged(&frame[ZEROS - n], n + len));
    }
    PASS();
}

/**
 * Noise of up to three receive buffers, ended by the abort sequence that a host sends before its first request; then
 * the undamaged request acts
 *
 * @verifies nffwmgt-nfcp-2@1
 */
TEST nfcp_link_test_noise(
    void)
{
    nfcp_link_test_t *link = &nfcp_link_test_a;
    uint8_t noise[3 * NFCP_PACKET_BUFFER_SIZE + 2];
    uint32_t random = 1;
    int len;
    int i;
    int n;

    for (n = 0; n < 200; n++) {
        len = (n * 4) % (int) (sizeof(noise) - 1);
        for (i = 0; i < len; i++) {
            random = random * 1664525u + 1013904223u;
            noise[i] = (uint8_t) (random >> 24);
        }
        noise[len] = 0x7d;
        noise[len + 1] = 0x7e;
        CHECK_CALL(nfcp_link_test_damaged(noise, len + 2));
    }
    CHECK_CALL(
        nfcp_link_test_request(link, NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, NFCP_LINK_TEST_SET_KP, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_link_test_kp(link, "\x40\x7d\x7e\x17"));
    PASS();
}

#define NFCP_LINK_TEST_WRITE_LEN (8 + 5)

/**
 * Writes the payload of WRITE of "hello" at offset 0
 */
static void nfcp_link_test_write_req(
    uint8_t dst[NFCP_LINK_TEST_WRITE_LEN])
{
    static const uint8_t data[5] = {'h', 'e', 'l', 'l', 'o'};
    uint32_t crc = crc32_update(0, data, sizeof(data));
    int i;

    for (i = 0; i < 4; i++) {
        dst[i] = 0;
        dst[4 + i] = (uint8_t) (crc >> (24 - 8 * i));
    }
    memcpy(&dst[8], data, sizeof(data));
}

/**
 * Sends link->request again, and checks that its reply is that of before
 */
static enum greatest_test_res nfcp_link_test_again(
    nfcp_link_test_t *link)
{
    uint8_t reply[NFCP_PACKET_BUFFER_SIZE];
    int len = link->reply_len;

    memcpy(reply, link->reply, (size_t) len);
    CHECK_CALL(nfcp_link_test_exchange(link));
    ASSERT_EQ(len, link->reply_len);
    ASSERT_MEM_EQ(reply, link->reply, (size_t) len);
    PASS();
}

/**
 * Sends a request twice. The repeat comes in a load, in which the request gets BUSY when it is executed.
 */
static enum greatest_test_res nfcp_link_test_twice(
    uint8_t cls,
    uint8_t op,
    const void *payload,
    int payload_len)
{
    nfcp_link_test_t *link = &nfcp_link_test_a;

    identity_init();
    CHECK_CALL(nfcp_link_test_request(link, cls, op, payload, payload_len, NFCP_STATUS_BUSY));
    identity_load_complete();
    CHECK_CALL(nfcp_link_test_request(link, cls, op, payload, payload_len, NFCP_STATUS_OK));
    identity_init();
    CHECK_CALL(nfcp_link_test_again(link));
    identity_load_complete();
    PASS();
}

/**
 * RESET and BOOTLOADER have no repeat: the device that restarted has no session
 *
 * @verifies nffwmgt-nfcp-3@1
 */
TEST nfcp_link_test_repeat(
    void)
{
    nfcp_link_test_t *link = &nfcp_link_test_a;
    uint8_t write[NFCP_LINK_TEST_WRITE_LEN];
    rtos_tick_t start;

    CHECK_CALL(nfcp_link_test_session(link, 1, true));
    CHECK_CALL(nfcp_link_test_again(link));

    nfcp_link_test_write_req(write);
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_FILE, NFCP_CLS_FILE_OP_OPEN, NFCP_LINK_TEST_TEXT("\x01/int/a")));
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_FILE, NFCP_CLS_FILE_OP_WRITE, write, sizeof(write)));
    /* CLOSE works in a load too, and changes nothing when it is executed again */
    CHECK_CALL(nfcp_link_test_request(link, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_CLOSE, "", 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_link_test_again(link));
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_FILE, NFCP_CLS_FILE_OP_RENAME, NFCP_LINK_TEST_TEXT("\0/int/a\0/int/b")));
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_FILE, NFCP_CLS_FILE_OP_REMOVE, NFCP_LINK_TEST_TEXT("/int/b")));
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_FILE, NFCP_CLS_FILE_OP_MKDIR, NFCP_LINK_TEST_TEXT("/int/d")));

    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, NFCP_LINK_TEST_SET_KP));

    CHECK_CALL(nfcp_link_test_twice(
        NFCP_CLS_MONITOR,
        NFCP_CLS_MONITOR_OP_OPEN,
        NFCP_LINK_TEST_TEXT(
            "\0\0\x01"
            "fast")));
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_SET_CHANNEL, NFCP_LINK_TEST_TEXT("\0\0@kp")));
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_START, NFCP_LINK_TEST_TEXT("\0\x01")));
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_STOP, "\0", 1));

    CHECK_CALL(
        nfcp_link_test_twice(NFCP_CLS_SIM, NFCP_CLS_SIM_OP_SET_INPUT, NFCP_LINK_TEST_TEXT("\x3f\x80\0\0setpoint")));
    CHECK_CALL(nfcp_link_test_twice(
        NFCP_CLS_SIM,
        NFCP_CLS_SIM_OP_SET_INPUT_BOOL,
        NFCP_LINK_TEST_TEXT(
            "\0\0\0\x01"
            "arm")));
    link->reached = 0;
    CHECK_CALL(
        nfcp_link_test_twice(NFCP_CLS_SIM, NFCP_CLS_SIM_OP_RUN_UNTIL, NFCP_LINK_TEST_TEXT("\0\0\0\0\0\0\x27\x10")));
    start = rtos_tick_count();
    while (link->reached == 0 && rtos_tick_count() - start < rtos_ms_to_ticks(NFCP_LINK_TEST_REPLY_MS)) {
        rtos_delay(1);
    }
    rtos_delay(20);
    ASSERT_EQ(1, link->reached);

    /* Last: the disk is the host's */
    CHECK_CALL(nfcp_link_test_twice(NFCP_CLS_FILE, NFCP_CLS_FILE_OP_EXPORT, NFCP_LINK_TEST_TEXT("int")));
    disk_access_reclaim(disk_access_get("int"));

    CHECK_CALL(nfcp_link_test_session(link, 0, false));
    CHECK_CALL(nfcp_link_test_again(link));
    PASS();
}

#define NFCP_LINK_TEST_MONITOR_OPEN             \
    NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_OPEN, \
        NFCP_LINK_TEST_TEXT(                    \
            "\0\0\x01"                          \
            "fast")

/**
 * Starts a stream of kp, and waits for a frame of it
 */
static enum greatest_test_res nfcp_link_test_stream(
    nfcp_link_test_t *link)
{
    int i;

    CHECK_CALL(nfcp_link_test_request(
        link, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_SET_CHANNEL, NFCP_LINK_TEST_TEXT("\0\0@kp"), NFCP_STATUS_OK));
    CHECK_CALL(nfcp_link_test_request(
        link, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_START, NFCP_LINK_TEST_TEXT("\0\x01"), NFCP_STATUS_OK));
    link->frames = 0;
    sc_trigger(sc_get("fast"));
    for (i = 0; i < NFCP_LINK_TEST_REPLY_MS && link->frames == 0; i++) {
        rtos_delay(1);
    }
    ASSERT_EQ(1, link->frames);
    PASS();
}

/**
 * Host a disappears in the transfer of a file, with live values running. Host b gets both after the 5 s of the session,
 * and not before.
 *
 * @verifies nffwmgt-nfcp-4@1
 */
TEST nfcp_link_test_silence(
    void)
{
    nfcp_link_test_t *a = &nfcp_link_test_a;
    nfcp_link_test_t *b = &nfcp_link_test_b;
    uint8_t write[NFCP_LINK_TEST_WRITE_LEN];
    rtos_tick_t start;
    rtos_tick_t elapsed;
    int frames;

    nfcp_link_test_write_req(write);
    CHECK_CALL(nfcp_link_test_session(b, 2, true));
    CHECK_CALL(nfcp_link_test_session(a, 1, true));
    CHECK_CALL(nfcp_link_test_request(
        a, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_OPEN, NFCP_LINK_TEST_TEXT("\x01/int/s"), NFCP_STATUS_OK));
    CHECK_CALL(nfcp_link_test_request(a, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_WRITE, write, sizeof(write), NFCP_STATUS_OK));
    CHECK_CALL(nfcp_link_test_request(a, NFCP_LINK_TEST_MONITOR_OPEN, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_link_test_stream(a));
    start = rtos_tick_count();
    CHECK_CALL(nfcp_link_test_session(a, 1, false));

    /* Both are in use until the session of a ends; b stays present */
    do {
        CHECK_CALL(nfcp_link_test_session(b, 2, false));
        nfcp_link_test_prepare(b, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_OPEN, NFCP_LINK_TEST_TEXT("\x01/int/s"));
        CHECK_CALL(nfcp_link_test_exchange(b));
        elapsed = rtos_tick_count() - start;
        ASSERT(elapsed < rtos_ms_to_ticks(NFCP_LINK_TEST_REPLY_MS));
        if (b->reply[NFCP_PKT_HDR_CALL_LEN] == NFCP_STATUS_OK) {
            break;
        }
        ASSERT_EQ(NFCP_STATUS_BUSY, b->reply[NFCP_PKT_HDR_CALL_LEN]);
        rtos_delay(rtos_ms_to_ticks(50));
    } while (true);
    ASSERT_GTE(elapsed, rtos_ms_to_ticks(5000));

    /* The same end of the session stops the stream, and leaves the monitor free */
    frames = a->frames;
    CHECK_CALL(nfcp_link_test_request(b, NFCP_LINK_TEST_MONITOR_OPEN, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_link_test_stream(b));
    ASSERT_EQ(frames, a->frames);

    /* The device has ended the session of a, so its return opens a new one */
    CHECK_CALL(
        nfcp_link_test_request(a, NFCP_CLS_FILE, NFCP_CLS_FILE_OP_READ, "\0\0\0\0\0\x05", 6, NFCP_STATUS_NOT_OPEN));
    CHECK_CALL(nfcp_link_test_session(a, 1, true));
    CHECK_CALL(nfcp_link_test_session(a, 0, false));
    CHECK_CALL(nfcp_link_test_session(b, 0, false));
    PASS();
}

/* A chunk of a file that has every byte with a meaning in the framing, longer than a packet of USB */
#define NFCP_LINK_TEST_CHUNK 96

typedef struct {
    uint8_t cls;
    uint8_t op;
    const void *payload;
    int payload_len;
    /* The first byte of the reply: the status, the result of a restart, or 0 as the upper byte of a count of CAP */
    uint8_t first;
    /* Bytes of the reply that depend on the time or on the requests before, from mask_at on */
    uint8_t mask_at;
    uint8_t mask_len;
} nfcp_link_test_case_t;

static uint8_t nfcp_link_test_chunk[8 + NFCP_LINK_TEST_CHUNK];

/*
 * Each operation that a host can request, with a reply that says more than an error where the program of the test has
 * one. Together they leave the device as it was, so the same requests can follow over the other port.
 */
static const nfcp_link_test_case_t nfcp_link_test_cases[] = {
    /* The operations of CAP, 0 to 3 */
    {NFCP_CLS_CAP, 0, NFCP_LINK_TEST_TEXT(""), 0, 0, 0},
    {NFCP_CLS_CAP, 1, NFCP_LINK_TEST_TEXT("\0\0\0\0\0"), 0, 0, 0},
    {NFCP_CLS_CAP, 2, NFCP_LINK_TEST_TEXT("\0\0\0\0\0"), 0, 0, 0},
    {NFCP_CLS_CAP, 3, NFCP_LINK_TEST_TEXT("\0\0\0\0\0"), 0, 0, 0},
    {NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_IDENTITY, NFCP_LINK_TEST_TEXT(""), 0, 0, 0},
    {NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_LOAD, NFCP_LINK_TEST_TEXT(""), 0, 0, 0},
    /* The time since the start */
    {NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_HEALTH, NFCP_LINK_TEST_TEXT(""), 0, 1, 4},
    {NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_SCHEDULE, NFCP_LINK_TEST_TEXT("\0\0"), 0, 0, 0},
    {NFCP_CLS_STATE, NFCP_CLS_STATE_OP_GET_CHIP_ID, NFCP_LINK_TEST_TEXT(""), 0, 0, 0},

    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_MKDIR, NFCP_LINK_TEST_TEXT("/int/p"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_OPEN, NFCP_LINK_TEST_TEXT("\x01/int/p/a"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_WRITE, nfcp_link_test_chunk, sizeof(nfcp_link_test_chunk), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_READ, NFCP_LINK_TEST_TEXT("\0\0\0\0\0\x60"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_CLOSE, NFCP_LINK_TEST_TEXT(""), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_RENAME, NFCP_LINK_TEST_TEXT("\0/int/p/a\0/int/p/b"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_STAT, NFCP_LINK_TEST_TEXT("/int/p/b"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_LIST, NFCP_LINK_TEST_TEXT("\0\0/int/p"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_CHECKSUM, NFCP_LINK_TEST_TEXT("\0\0\0\0\0\0\x01\0/int/p/b"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_REMOVE, NFCP_LINK_TEST_TEXT("/int/p/b"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_REMOVE, NFCP_LINK_TEST_TEXT("/int/p"), 0, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_STAT, NFCP_LINK_TEST_TEXT("/int/p"), NFCP_STATUS_NOT_FOUND, 0, 0},

    {NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_LIST, NFCP_LINK_TEST_TEXT("\0\0"), 0, 0, 0},
    {NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_SET, NFCP_LINK_TEST_SET_KP, 0, 0, 0},
    {NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_GET, NFCP_LINK_TEST_TEXT("kp"), 0, 0, 0},
    /* The count of changes */
    {NFCP_CLS_PARAM, NFCP_CLS_PARAM_OP_GET_DIGEST, NFCP_LINK_TEST_TEXT(""), 0, 3, 4},

    {NFCP_CLS_MONITOR,
     NFCP_CLS_MONITOR_OP_OPEN,
     NFCP_LINK_TEST_TEXT(
         "\0\0\x01"
         "fast"),
     0,
     0,
     0},
    {NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_LIST, NFCP_LINK_TEST_TEXT("\0"), 0, 0, 0},
    {NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_SET_CHANNEL, NFCP_LINK_TEST_TEXT("\0\0@kp"), 0, 0, 0},
    {NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_START, NFCP_LINK_TEST_TEXT("\0\x01"), 0, 0, 0},
    {NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_STOP, NFCP_LINK_TEST_TEXT("\0"), 0, 0, 0},

    {NFCP_CLS_SIM, NFCP_CLS_SIM_OP_GET_STATE, NFCP_LINK_TEST_TEXT(""), 0, 0, 0},
    {NFCP_CLS_SIM, NFCP_CLS_SIM_OP_SET_INPUT, NFCP_LINK_TEST_TEXT("\x3f\x80\0\0setpoint"), 0, 0, 0},
    {NFCP_CLS_SIM,
     NFCP_CLS_SIM_OP_SET_INPUT_BOOL,
     NFCP_LINK_TEST_TEXT(
         "\0\0\0\x01"
         "arm"),
     0,
     0,
     0},
    /* The time has passed */
    {NFCP_CLS_SIM, NFCP_CLS_SIM_OP_RUN_UNTIL, NFCP_LINK_TEST_TEXT("\0\0\0\0\0\0\0\x01"), NFCP_STATUS_RANGE, 0, 0},

    /* Refused by the input of the node, so the program does not restart */
    {NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_RESET, NFCP_LINK_TEST_TEXT(""), NFCP_CLS_MGMT_RESET_BLOCKED, 0, 0},
    {NFCP_CLS_MGMT, NFCP_CLS_MGMT_OP_BOOTLOADER, NFCP_LINK_TEST_TEXT(""), NFCP_CLS_MGMT_RESET_UNSUPPORTED, 0, 0},
    {NFCP_CLS_FILE, NFCP_CLS_FILE_OP_EXPORT, NFCP_LINK_TEST_TEXT("int"), 0, 0, 0},
};

#define NFCP_LINK_TEST_CASES ((int) (sizeof(nfcp_link_test_cases) / sizeof(nfcp_link_test_cases[0])))

/* The replies over one port, a length and the bytes of each */
typedef struct {
    int len;
    uint8_t bytes[NFCP_PACKET_BUFFER_SIZE];
} nfcp_link_test_reply_t;

/**
 * Sends each request over a port, and stores the replies
 */
static enum greatest_test_res nfcp_link_test_all(
    nfcp_link_test_t *link,
    nfcp_link_test_reply_t *replies)
{
    bool *block = (bool *) lk_find("@block", &(lk_type_t) {0});
    int i;

    CHECK_CALL(nfcp_link_test_session(link, 3, true));
    for (i = 0; i < NFCP_LINK_TEST_CASES; i++) {
        const nfcp_link_test_case_t *item = &nfcp_link_test_cases[i];

        *block = item->cls == NFCP_CLS_MGMT;
        nfcp_link_test_prepare(link, item->cls, item->op, item->payload, item->payload_len);
        CHECK_CALL(nfcp_link_test_exchange(link));
        ASSERT_EQ_FMT(item->cls << 8 | item->op, link->reply[0] >> 2 << 8 | link->reply[1], "%#x");
        replies[i].len = link->reply_len - NFCP_PKT_HDR_CALL_LEN;
        ASSERT(replies[i].len > 0);
        memcpy(replies[i].bytes, &link->reply[NFCP_PKT_HDR_CALL_LEN], (size_t) replies[i].len);
        memset(&replies[i].bytes[item->mask_at], 0, item->mask_len);
        ASSERT_EQ_FMT((unsigned) item->first, (unsigned) replies[i].bytes[0], "%u");
    }
    *block = false;
    disk_access_reclaim(disk_access_get("int"));
    CHECK_CALL(nfcp_link_test_session(link, 0, false));
    PASS();
}

/**
 * The same requests over a port that receives byte by byte, as a slow serial port, and over one that receives packets
 * of 64 bytes, as USB, give the same replies
 *
 * @verifies nffwmgt-nfcp-1@1
 */
TEST nfcp_link_test_ports(
    void)
{
    static nfcp_link_test_reply_t serial[NFCP_LINK_TEST_CASES];
    static nfcp_link_test_reply_t usb[NFCP_LINK_TEST_CASES];
    nfcp_link_test_t *a = &nfcp_link_test_a;
    nfcp_link_test_t *b = &nfcp_link_test_b;
    uint8_t *data = &nfcp_link_test_chunk[8];
    uint32_t crc;
    int i;

    for (i = 0; i < NFCP_LINK_TEST_CHUNK; i++) {
        data[i] = (uint8_t) (i % 4 == 0 ? 0x7e : i % 4 == 1 ? 0x7d : i);
    }
    crc = crc32_update(0, data, NFCP_LINK_TEST_CHUNK);
    for (i = 0; i < 4; i++) {
        nfcp_link_test_chunk[4 + i] = (uint8_t) (crc >> (24 - 8 * i));
    }

    a->rx_part = 1;
    b->rx_part = 64;
    CHECK_CALL(nfcp_link_test_all(a, serial));
    CHECK_CALL(nfcp_link_test_all(b, usb));
    a->rx_part = NFCP_LINK_TEST_RX_SIZE;
    b->rx_part = NFCP_LINK_TEST_RX_SIZE;
    for (i = 0; i < NFCP_LINK_TEST_CASES; i++) {
        ASSERT_EQ_FMT(serial[i].len, usb[i].len, "%d");
        ASSERT_MEM_EQ(serial[i].bytes, usb[i].bytes, (size_t) serial[i].len);
    }
    PASS();
}

/* The bad link runs first: nfcp_link_test_noise() changes kp */
SUITE(nfcp_link_test_suite)
{
    RUN_TEST(nfcp_link_test_wrong_bit);
    RUN_TEST(nfcp_link_test_missing_bytes);
    RUN_TEST(nfcp_link_test_zeros);
    RUN_TEST(nfcp_link_test_noise);
    RUN_TEST(nfcp_link_test_repeat);
    RUN_TEST(nfcp_link_test_silence);
    RUN_TEST(nfcp_link_test_ports);
}

GREATEST_MAIN_DEFS();

static int nfcp_link_test_start(
    nfcp_link_test_t *link,
    const char *name)
{
    static char block[] = "@block";
    md_arg_t args[] = {
        [NFCP_ARG_SERIAL] = {.iface = test_if_handle(&link->serial.header, PP_SERIAL)},
        [NFCP_ARG_PROHIBIT_WRITE] = {.name = block},
    };

    link->serial.configure = nfcp_link_test_configure;
    link->serial.tx_write = nfcp_link_test_tx_write;
    link->serial.tx_wait_done = nfcp_link_test_tx_wait_done;
    link->serial.rx_read = nfcp_link_test_rx_read;
    link->rx_part = NFCP_LINK_TEST_RX_SIZE;
    return nfcp_init(NULL, name, args, test_alloc(nfcp_storage_size));
}

static void nfcp_link_test_task(
    void *storage)
{
    if (!test_disk_start() || test_disk_load(nfcp_link_test_cfg, strlen(nfcp_link_test_cfg)) < 0 ||
        nfcp_link_test_start(&nfcp_link_test_a, "a") < 0 || nfcp_link_test_start(&nfcp_link_test_b, "b") < 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    disk_access_allow_export(disk_access_get("int"));
    RUN_SUITE(nfcp_link_test_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, nfcp_link_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
