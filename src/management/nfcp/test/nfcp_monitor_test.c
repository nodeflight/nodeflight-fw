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
 * Checks the class MONITOR and the streams of the module `monitor` (docs/nfcp-specification.md, section 7.4), on
 * monitors, schedules and outputs of a loaded configuration. Two NFCP instances send through the real transmission of
 * nfcp.c to serial ports that keep each packet; the real task of each monitor sends the frames.
 *
 * The tests run in a task of the priority of the NFCP task, as the handlers do on a device: below the schedules, so a
 * trigger returns after the run, and equal to the senders, which run when the test waits.
 */

#include "management/nfcp/test/test_nfcp.h"
#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_cls_file.h"
#include "management/nfcp/nfcp_cls_mgmt.h"
#include "management/nfcp/nfcp_cls_monitor.h"
#include "management/nfcp/nfcp_cls_sim.h"
#include "management/nfcp/nfcp_frame.h"
#include "management/nfcp/nfcp_monitor.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "integration/stage.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The monitors, by the order of their lines */
#define NFCP_MONITOR_TEST_FAST  0
#define NFCP_MONITOR_TEST_SLOW  1
#define NFCP_MONITOR_TEST_SMALL 2
#define NFCP_MONITOR_TEST_LONG  3
#define NFCP_MONITOR_TEST_COUNT 4

/* 40 bytes */
#define NFCP_MONITOR_TEST_NAME_40 "abcdefghijabcdefghijabcdefghijabcdefghij"
#define NFCP_MONITOR_TEST_NAME    NFCP_MONITOR_TEST_NAME_40 NFCP_MONITOR_TEST_NAME_40 NFCP_MONITOR_TEST_NAME_40 "k"

/*
 * Each schedule is its own source, with a decimation factor that the test never reaches: only the test triggers it. The
 * test counts the runs in @n.
 */
static const char nfcp_monitor_test_cfg[] = "begin mon 0.1\n"
                                            "sch fast 1\n"
                                            "sch slow 0\n"
                                            "mod - sch_manual fast 8000\n"
                                            "mod - sch_manual slow 100\n"
                                            "var kp float 1.5\n"
                                            "var armed bool true\n"
                                            "var n int 0\n"
                                            "mod sum add_f fast @kp @kp\n"
                                            "mod permit arming_always fast\n"
                                            "mod notch notch_coef_f fast @kp 100 200\n"
                                            "mod mon_fast monitor 16 8192\n"
                                            "mod mon_slow monitor 4 1026\n"
                                            "mod - monitor 1 384\n"
                                            "mod " NFCP_MONITOR_TEST_NAME " monitor 29 3968\n"
                                            "end mon\n";

#define NFCP_MONITOR_TEST_PACKETS 512

typedef struct {
    int len;
    uint8_t data[NFCP_MAX_PACKET_LENGTH];
} nfcp_monitor_test_packet_t;

/* A link: the serial port keeps the packets that the device sends, without the log messages */
typedef struct {
    if_serial_t serial;
    nfcp_t nfcp;
    nfcp_monitor_test_packet_t packets[NFCP_MONITOR_TEST_PACKETS];
    volatile int count;
    /* Ticks that the transmission of a frame of MONITOR blocks */
    volatile rtos_tick_t stall;
    /* Runs of the schedule fast with each packet, until the list is full */
    volatile int packet_runs;
    /* A transmission is blocked */
    volatile bool stalled;
    uint8_t seq;
} nfcp_monitor_test_link_t;

static nfcp_monitor_test_link_t nfcp_monitor_test_a;
static nfcp_monitor_test_link_t nfcp_monitor_test_b;

static bool nfcp_monitor_test_prohibit_write;

static sc_t *nfcp_monitor_test_fast;
static sc_t *nfcp_monitor_test_slow;
static int32_t *nfcp_monitor_test_n;

/* The packet of the abort sequence in the list */
#define NFCP_MONITOR_TEST_ABORT 0

static void nfcp_monitor_test_runs(
    sc_t *sched,
    int count);

static int nfcp_monitor_test_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    nfcp_monitor_test_link_t *link = (nfcp_monitor_test_link_t *) iface;
    nfcp_monitor_test_packet_t *packet;
    uint8_t frame[NFCP_PACKET_BUFFER_SIZE];
    int len = NFCP_MONITOR_TEST_ABORT;

    memcpy(frame, buf, (size_t) bytes);
    if (!(bytes == 2 && frame[0] == 0x7d && frame[1] == 0x7e)) {
        len = nfcp_frame_decode(frame, bytes);
        if (len >= 2 && frame[0] == 0x00 && frame[1] == NFCP_CLS_MGMT_OP_LOG_MESSAGE) {
            return bytes;
        }
    }
    if (len >= 2 && frame[0] == NFCP_CLS_MONITOR << 2 && link->stall > 0) {
        link->stalled = true;
        rtos_delay(link->stall);
        link->stalled = false;
    }
    if (link->count < NFCP_MONITOR_TEST_PACKETS && len <= NFCP_MAX_PACKET_LENGTH) {
        packet = &link->packets[link->count];
        packet->len = len;
        if (len > 0) {
            memcpy(packet->data, frame, (size_t) len);
        }
        link->count++;
        nfcp_monitor_test_runs(nfcp_monitor_test_fast, link->packet_runs);
    }
    return bytes;
}

static void nfcp_monitor_test_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
}

/**
 * Forgets the packets sent so far
 */
static void nfcp_monitor_test_clear(
    nfcp_monitor_test_link_t *link)
{
    link->count = 0;
}

/**
 * Returns the n-th frame of a monitor from packet *at on, and moves *at behind it; NULL without one
 */
static const nfcp_monitor_test_packet_t *nfcp_monitor_test_next_frame(
    const nfcp_monitor_test_link_t *link,
    int *at)
{
    while (*at < link->count) {
        const nfcp_monitor_test_packet_t *packet = &link->packets[(*at)++];

        if (packet->len >= 2 && packet->data[0] == NFCP_CLS_MONITOR << 2) {
            return packet;
        }
    }
    return NULL;
}

static int nfcp_monitor_test_frame_count(
    const nfcp_monitor_test_link_t *link,
    int at)
{
    int count = 0;

    while (nfcp_monitor_test_next_frame(link, &at) != NULL) {
        count++;
    }
    return count;
}

static uint32_t nfcp_monitor_test_get_u32(
    const uint8_t *src)
{
    return (uint32_t) src[0] << 24 | (uint32_t) src[1] << 16 | (uint32_t) src[2] << 8 | src[3];
}

/**
 * Runs the handler of a request and finds its response among the packets sent
 *
 * @return the position of the response in the packets of the link, or -1
 */
static int nfcp_monitor_test_call(
    nfcp_monitor_test_link_t *link,
    const nfcp_cls_t *cls,
    uint8_t op,
    const void *payload,
    int payload_len)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    int i = link->count;

    link->seq++;
    memcpy(req, payload, (size_t) payload_len);
    cls->ops[op].handler(&link->nfcp, link->nfcp.class_storage[cls->cls_id], true, link->seq, req, payload_len);
    for (; i < link->count; i++) {
        const nfcp_monitor_test_packet_t *packet = &link->packets[i];

        if (packet->len >= 3 && packet->data[0] == (cls->cls_id << 2 | 3) && packet->data[1] == op &&
            packet->data[2] == link->seq) {
            return i;
        }
    }
    return -1;
}

/* The payload of the last response, from the status byte on */
static const uint8_t *nfcp_monitor_test_resp;
static int nfcp_monitor_test_resp_len;
static int nfcp_monitor_test_resp_at;

/**
 * Sends a request of MONITOR, the bytes of fixed and a name, and checks the status; a status other than OK is alone
 */
static enum greatest_test_res nfcp_monitor_test_request(
    nfcp_monitor_test_link_t *link,
    uint8_t op,
    const void *fixed,
    int fixed_len,
    const void *name,
    int name_len,
    nfcp_status_t status)
{
    uint8_t payload[NFCP_MAX_PACKET_LENGTH];
    int at;

    memcpy(payload, fixed, (size_t) fixed_len);
    memcpy(&payload[fixed_len], name, (size_t) name_len);
    at = nfcp_monitor_test_call(link, &nfcp_cls_monitor, op, payload, fixed_len + name_len);
    ASSERTm("No response", at >= 0);
    nfcp_monitor_test_resp_at = at;
    nfcp_monitor_test_resp = &link->packets[at].data[NFCP_PKT_HDR_CALL_LEN];
    nfcp_monitor_test_resp_len = link->packets[at].len - NFCP_PKT_HDR_CALL_LEN;
    ASSERT_GTE(nfcp_monitor_test_resp_len, 1);
    ASSERT_EQ_FMT((unsigned) status, (unsigned) nfcp_monitor_test_resp[0], "%u");
    if (status != NFCP_STATUS_OK) {
        ASSERT_EQ(1, nfcp_monitor_test_resp_len);
    }
    PASS();
}

static enum greatest_test_res nfcp_monitor_test_list(
    nfcp_monitor_test_link_t *link,
    uint8_t index,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_monitor_test_request(link, NFCP_CLS_MONITOR_OP_LIST, &index, 1, "", 0, status));
    PASS();
}

static enum greatest_test_res nfcp_monitor_test_open(
    nfcp_monitor_test_link_t *link,
    uint8_t index,
    uint16_t decimation,
    const char *sched,
    nfcp_status_t status)
{
    const uint8_t fixed[3] = {index, (uint8_t) (decimation >> 8), (uint8_t) decimation};

    CHECK_CALL(nfcp_monitor_test_request(
        link, NFCP_CLS_MONITOR_OP_OPEN, fixed, sizeof(fixed), sched, (int) strlen(sched), status));
    PASS();
}

static enum greatest_test_res nfcp_monitor_test_channel(
    nfcp_monitor_test_link_t *link,
    uint8_t index,
    uint8_t channel,
    const char *output,
    nfcp_status_t status)
{
    const uint8_t fixed[2] = {index, channel};

    CHECK_CALL(nfcp_monitor_test_request(
        link, NFCP_CLS_MONITOR_OP_SET_CHANNEL, fixed, sizeof(fixed), output, (int) strlen(output), status));
    PASS();
}

static enum greatest_test_res nfcp_monitor_test_start(
    nfcp_monitor_test_link_t *link,
    uint8_t index,
    uint8_t count,
    nfcp_status_t status)
{
    const uint8_t fixed[2] = {index, count};

    CHECK_CALL(nfcp_monitor_test_request(link, NFCP_CLS_MONITOR_OP_START, fixed, sizeof(fixed), "", 0, status));
    PASS();
}

static enum greatest_test_res nfcp_monitor_test_stop(
    nfcp_monitor_test_link_t *link,
    uint8_t index,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_monitor_test_request(link, NFCP_CLS_MONITOR_OP_STOP, &index, 1, "", 0, status));
    PASS();
}

/**
 * Opens a session through MGMT SESSION_ID, or ends it with id 0
 */
static enum greatest_test_res nfcp_monitor_test_session(
    nfcp_monitor_test_link_t *link,
    uint8_t id)
{
    const uint8_t payload[4] = {0, 0, 0, id};

    ASSERT(nfcp_monitor_test_call(link, &nfcp_cls_mgmt, NFCP_CLS_MGMT_OP_SESSION_ID, payload, 4) >= 0);
    ASSERT_EQ(id != 0, nfcp_cls_mgmt_has_session(&link->nfcp));
    PASS();
}

/**
 * Starts a stream of count channels, all @n, with the run counter at 0
 */
static enum greatest_test_res nfcp_monitor_test_stream(
    nfcp_monitor_test_link_t *link,
    uint8_t index,
    uint16_t decimation,
    const char *sched,
    uint8_t count)
{
    uint8_t i;

    *nfcp_monitor_test_n = 0;
    CHECK_CALL(nfcp_monitor_test_open(link, index, decimation, sched, NFCP_STATUS_OK));
    for (i = 0; i < count; i++) {
        CHECK_CALL(nfcp_monitor_test_channel(link, index, i, "@n", NFCP_STATUS_OK));
    }
    CHECK_CALL(nfcp_monitor_test_start(link, index, count, NFCP_STATUS_OK));
    PASS();
}

/* Above the NFCP task and the senders, below the schedules */
#define NFCP_MONITOR_TEST_BURST_TASK "burst", 256, 3

static rtos_task_t *nfcp_monitor_test_burst_task;
static sc_t *nfcp_monitor_test_burst_sched;
static int nfcp_monitor_test_burst_count;

static void nfcp_monitor_test_runs(
    sc_t *sched,
    int count)
{
    while (count-- > 0) {
        sc_trigger(sched);
        (*nfcp_monitor_test_n)++;
    }
}

static void nfcp_monitor_test_burst(
    void *storage)
{
    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, RTOS_WAIT_FOREVER);
        nfcp_monitor_test_runs(nfcp_monitor_test_burst_sched, nfcp_monitor_test_burst_count);
    }
}

/**
 * Runs a schedule count times; @n counts the runs
 *
 * No sender runs before the last one: they run in a task above the senders.
 */
static void nfcp_monitor_test_trigger(
    sc_t *sched,
    int count)
{
    nfcp_monitor_test_burst_sched = sched;
    nfcp_monitor_test_burst_count = count;
    rtos_task_notify(nfcp_monitor_test_burst_task, RTOS_NOTIFY_EVENT, 1);
}

/**
 * Checks a frame of a stream of nfcp_monitor_test_stream(): its monitor, and samples first to first + samples - 1 with
 * the values of their runs
 */
static enum greatest_test_res nfcp_monitor_test_frame(
    const nfcp_monitor_test_packet_t *frame,
    uint8_t index,
    uint8_t channels,
    uint32_t decimation,
    uint32_t first,
    uint32_t samples)
{
    const uint8_t *src;
    uint32_t i;
    uint8_t c;

    ASSERTm("No frame", frame != NULL);
    ASSERT_EQ(NFCP_CLS_MONITOR_OP_FRAME, frame->data[1]);
    ASSERT_EQ(index, frame->data[2]);
    ASSERT_EQ_FMT(first, nfcp_monitor_test_get_u32(&frame->data[3]), "%u");
    ASSERT_EQ(7 + samples * 4 * (1u + channels), frame->len);
    src = &frame->data[7];
    for (i = first; i < first + samples; i++) {
        if (i == 0) {
            ASSERT_EQ(0, nfcp_monitor_test_get_u32(src));
        }
        src += 4;
        for (c = 0; c < channels; c++) {
            ASSERT_EQ_FMT(i * decimation, nfcp_monitor_test_get_u32(src), "%u");
            src += 4;
        }
    }
    PASS();
}

/* LIST needs no session, and gives the arguments and the name of each line */
TEST nfcp_monitor_test_list_entries(
    void)
{
    static const uint8_t fast[] = {0, 4, 16, 0, 0, 0x20, 0, 0, 'm', 'o', 'n', '_', 'f', 'a', 's', 't'};
    /* 1026 bytes give 1024, whole words */
    static const uint8_t slow[] = {0, 4, 4, 0, 0, 4, 0, 0, 'm', 'o', 'n', '_', 's', 'l', 'o', 'w'};
    static const uint8_t small[] = {0, 4, 1, 0, 0, 1, 0x80, 0};
    static const uint8_t big[] = {0, 4, 29, 0, 0, 0x0f, 0x80, 0};

    ASSERT_FALSE(nfcp_cls_mgmt_has_session(&nfcp_monitor_test_a.nfcp));
    CHECK_CALL(nfcp_monitor_test_list(&nfcp_monitor_test_a, 0, NFCP_STATUS_OK));
    ASSERT_EQ(sizeof(fast), nfcp_monitor_test_resp_len);
    ASSERT_MEM_EQ(fast, nfcp_monitor_test_resp, sizeof(fast));
    CHECK_CALL(nfcp_monitor_test_list(&nfcp_monitor_test_a, 1, NFCP_STATUS_OK));
    ASSERT_EQ(sizeof(slow), nfcp_monitor_test_resp_len);
    ASSERT_MEM_EQ(slow, nfcp_monitor_test_resp, sizeof(slow));
    /* An unnamed instance has an empty name */
    CHECK_CALL(nfcp_monitor_test_list(&nfcp_monitor_test_a, 2, NFCP_STATUS_OK));
    ASSERT_EQ(sizeof(small), nfcp_monitor_test_resp_len);
    ASSERT_MEM_EQ(small, nfcp_monitor_test_resp, sizeof(small));
    /* A name of 121 bytes is cut to the packet */
    CHECK_CALL(nfcp_monitor_test_list(&nfcp_monitor_test_a, 3, NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_MAX_PACKET_LENGTH - NFCP_PKT_HDR_CALL_LEN, nfcp_monitor_test_resp_len);
    ASSERT_MEM_EQ(big, nfcp_monitor_test_resp, sizeof(big));
    ASSERT_MEM_EQ(
        NFCP_MONITOR_TEST_NAME, &nfcp_monitor_test_resp[sizeof(big)], nfcp_monitor_test_resp_len - sizeof(big));

    CHECK_CALL(nfcp_monitor_test_list(&nfcp_monitor_test_a, NFCP_MONITOR_TEST_COUNT, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_list(&nfcp_monitor_test_a, 255, NFCP_STATUS_NOT_FOUND));
    PASS();
}

/* FRAME is sent by the device only */
TEST nfcp_monitor_test_ops(
    void)
{
    int i;

    ASSERT_EQ(NFCP_CLS_MONITOR_OP_FRAME, nfcp_cls_monitor.num_ops);
    for (i = 0; i < nfcp_cls_monitor.num_ops; i++) {
        ASSERT(nfcp_cls_monitor.ops[i].handle_call && !nfcp_cls_monitor.ops[i].handle_info);
    }
    PASS();
}

TEST nfcp_monitor_test_loading(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    uint8_t op;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    identity_init();
    for (op = 0; op < NFCP_CLS_MONITOR_NUM_OPS; op++) {
        CHECK_CALL(nfcp_monitor_test_request(a, op, "", 0, "", 0, NFCP_STATUS_BUSY));
    }
    identity_load_complete();
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/* Another payload length, before the session is checked */
TEST nfcp_monitor_test_invalid(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    static const uint8_t zero[3];

    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_LIST, zero, 0, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_LIST, zero, 2, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_OPEN, zero, 2, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_SET_CHANNEL, zero, 1, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_START, zero, 1, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_START, zero, 3, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_STOP, zero, 0, "", 0, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_STOP, zero, 2, "", 0, NFCP_STATUS_INVALID));
    PASS();
}

TEST nfcp_monitor_test_no_session(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;

    ASSERT_FALSE(nfcp_cls_mgmt_has_session(&a->nfcp));
    CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "fast", NFCP_STATUS_NO_SESSION));
    CHECK_CALL(nfcp_monitor_test_channel(a, 0, 0, "@n", NFCP_STATUS_NO_SESSION));
    CHECK_CALL(nfcp_monitor_test_start(a, 0, 1, NFCP_STATUS_NO_SESSION));
    CHECK_CALL(nfcp_monitor_test_stop(a, 0, NFCP_STATUS_NO_SESSION));
    PASS();
}

TEST nfcp_monitor_test_open_status(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    float period = 1.0f / 8000;
    uint32_t word;

    /* A privileged module: its storage is kernel memory */
    ASSERT(stage_get_count() > 0);
    ASSERT_EQ(0, stage_get_by_address(nfcp_monitor_get_by_index(0)));

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_open(a, NFCP_MONITOR_TEST_COUNT, 1, "fast", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "fas", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(
        nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_OPEN, "\0\0\1", 3, "fast\0x", 6, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_open(a, 0, 0, "fast", NFCP_STATUS_RANGE));
    /* None of them took the monitor */
    ASSERT_EQ(NFCP_MONITOR_FREE, nfcp_monitor_get_state(nfcp_monitor_get_by_index(0)));

    CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "fast", NFCP_STATUS_OK));
    memcpy(&word, &period, sizeof(word));
    ASSERT_EQ(5, nfcp_monitor_test_resp_len);
    ASSERT_EQ_FMT(word, nfcp_monitor_test_get_u32(&nfcp_monitor_test_resp[1]), "0x%08x");
    CHECK_CALL(nfcp_monitor_test_list(a, 0, NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_MONITOR_OPEN, nfcp_monitor_test_resp[7]);
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    ASSERT_EQ(NFCP_MONITOR_FREE, nfcp_monitor_get_state(nfcp_monitor_get_by_index(0)));
    PASS();
}

TEST nfcp_monitor_test_channel_status(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_channel(a, NFCP_MONITOR_TEST_COUNT, 0, "@n", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "@n", NFCP_STATUS_NOT_OPEN));
    CHECK_CALL(nfcp_monitor_test_open(a, 1, 1, "fast", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 4, "@n", NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "sum.in", NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "", NFCP_STATUS_NOT_FOUND));
    /* A permit to arm is no value; RANGE comes first */
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "permit.out", NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 4, "permit.out", NFCP_STATUS_RANGE));
    /* Nor is a vector */
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "notch.coef", NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 1, NFCP_STATUS_RANGE));
    CHECK_CALL(
        nfcp_monitor_test_request(a, NFCP_CLS_MONITOR_OP_SET_CHANNEL, "\1\0", 2, "@n\0", 3, NFCP_STATUS_NOT_FOUND));

    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "sum.out", NFCP_STATUS_OK));
    ASSERT_EQ(2, nfcp_monitor_test_resp_len);
    ASSERT_EQ(LK_TYPE_FLOAT, nfcp_monitor_test_resp[1]);
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 1, "@armed", NFCP_STATUS_OK));
    ASSERT_EQ(LK_TYPE_BOOL, nfcp_monitor_test_resp[1]);
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 3, "@n", NFCP_STATUS_OK));
    ASSERT_EQ(LK_TYPE_INT, nfcp_monitor_test_resp[1]);

    CHECK_CALL(nfcp_monitor_test_start(a, 1, 2, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "@n", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

TEST nfcp_monitor_test_start_status(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_start(a, NFCP_MONITOR_TEST_COUNT, 1, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 1, NFCP_STATUS_NOT_OPEN));
    CHECK_CALL(nfcp_monitor_test_open(a, 1, 1, "fast", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 0, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 1, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "@n", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 2, "@n", NFCP_STATUS_OK));
    /* Channel 1 is not set */
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 3, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 1, "@n", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 5, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 3, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_list(a, 1, NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_MONITOR_RUNNING, nfcp_monitor_test_resp[7]);
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 2, NFCP_STATUS_BUSY));

    /* OPEN of the running monitor stops it and unsets its channels */
    CHECK_CALL(nfcp_monitor_test_open(a, 1, 1, "fast", NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_MONITOR_OPEN, nfcp_monitor_get_state(nfcp_monitor_get_by_index(1)));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 1, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

TEST nfcp_monitor_test_stop_status(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_stop(a, NFCP_MONITOR_TEST_COUNT, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_monitor_test_stop(a, 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_stream(a, 0, 1, "fast", 1));
    CHECK_CALL(nfcp_monitor_test_stop(a, 0, NFCP_STATUS_OK));
    ASSERT_EQ(NFCP_MONITOR_FREE, nfcp_monitor_get_state(nfcp_monitor_get_by_index(0)));
    CHECK_CALL(nfcp_monitor_test_stop(a, 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "fast", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_stop(a, 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_start(a, 0, 1, NFCP_STATUS_NOT_OPEN));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/* A monitor serves one link at a time: open and running, until STOP or the end of the session */
TEST nfcp_monitor_test_two_links(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    nfcp_monitor_test_link_t *b = &nfcp_monitor_test_b;
    int i;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_session(b, 2));
    for (i = 0; i < 2; i++) {
        if (i == 0) {
            CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "fast", NFCP_STATUS_OK));
        } else {
            CHECK_CALL(nfcp_monitor_test_stream(a, 0, 1, "fast", 2));
        }
        CHECK_CALL(nfcp_monitor_test_open(b, 0, 1, "fast", NFCP_STATUS_BUSY));
        CHECK_CALL(nfcp_monitor_test_channel(b, 0, 0, "@n", NFCP_STATUS_BUSY));
        CHECK_CALL(nfcp_monitor_test_start(b, 0, 2, NFCP_STATUS_BUSY));
        CHECK_CALL(nfcp_monitor_test_stop(b, 0, NFCP_STATUS_BUSY));
        CHECK_CALL(nfcp_monitor_test_list(b, 0, NFCP_STATUS_OK));
        ASSERT_EQ(i == 0 ? NFCP_MONITOR_OPEN : NFCP_MONITOR_RUNNING, nfcp_monitor_test_resp[7]);
    }

    /* The end of the session of b leaves the stream of a, which goes to a alone; another monitor is free for b */
    CHECK_CALL(nfcp_monitor_test_session(b, 0));
    CHECK_CALL(nfcp_monitor_test_session(b, 3));
    CHECK_CALL(nfcp_monitor_test_stream(b, 2, 1, "slow", 1));
    nfcp_monitor_test_clear(a);
    nfcp_monitor_test_clear(b);
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 10);
    rtos_delay(2);
    ASSERT_EQ(1, nfcp_monitor_test_frame_count(a, 0));
    ASSERT_EQ(0, nfcp_monitor_test_frame_count(b, 0));

    CHECK_CALL(nfcp_monitor_test_stop(a, 0, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_open(b, 0, 1, "fast", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "fast", NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_monitor_test_session(b, 0));
    CHECK_CALL(nfcp_monitor_test_open(a, 0, 1, "fast", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/* 2 values give 10 samples per frame: the 10th sample sends it, and fewer samples wait 50 ms */
TEST nfcp_monitor_test_frames(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    int at = 0;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_stream(a, 0, 1, "fast", 2));
    nfcp_monitor_test_clear(a);
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 9);
    rtos_delay(5);
    ASSERT_EQ(0, a->count);
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 1);
    rtos_delay(2);
    ASSERT_EQ(1, a->count);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 2, 1, 0, 10));

    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 3);
    rtos_delay(20);
    ASSERT_EQ(1, a->count);
    rtos_delay(60);
    ASSERT_EQ(2, a->count);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 2, 1, 10, 3));

    /* Several frames at once; the rest follows after 50 ms */
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 25);
    rtos_delay(5);
    ASSERT_EQ(4, a->count);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 2, 1, 13, 10));
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 2, 1, 23, 10));
    rtos_delay(60);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 2, 1, 33, 5));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/**
 * The values of each type as `value` fields, and one sample of 29 values, which fills a frame
 *
 * @verifies nffwmgt-val-1@1
 */
TEST nfcp_monitor_test_values(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    const nfcp_monitor_test_packet_t *frame;
    int at = 0;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_open(a, 1, 1, "fast", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 0, "sum.out", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 1, "@armed", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_channel(a, 1, 2, "@n", NFCP_STATUS_OK));
    CHECK_CALL(nfcp_monitor_test_start(a, 1, 3, NFCP_STATUS_OK));
    nfcp_monitor_test_clear(a);
    *nfcp_monitor_test_n = -7;
    sc_trigger(nfcp_monitor_test_fast);
    rtos_delay(70);
    frame = nfcp_monitor_test_next_frame(a, &at);
    ASSERT(frame != NULL);
    ASSERT_EQ(7 + 16, frame->len);
    /* 1.5 + 1.5 of this run: the sample follows the clients */
    ASSERT_EQ_FMT(0x40400000u, nfcp_monitor_test_get_u32(&frame->data[11]), "0x%08x");
    ASSERT_EQ_FMT(1u, nfcp_monitor_test_get_u32(&frame->data[15]), "0x%08x");
    ASSERT_EQ_FMT(0xfffffff9u, nfcp_monitor_test_get_u32(&frame->data[19]), "0x%08x");

    CHECK_CALL(nfcp_monitor_test_stream(a, 3, 1, "fast", 29));
    nfcp_monitor_test_clear(a);
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 2);
    rtos_delay(2);
    at = 0;
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 3, 29, 1, 0, 1));
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 3, 29, 1, 1, 1));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/* Every 100th run, on two monitors with a schedule each */
TEST nfcp_monitor_test_two_monitors(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    int at = 0;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_stream(a, 0, 100, "fast", 1));
    CHECK_CALL(nfcp_monitor_test_stream(a, 1, 1, "slow", 1));
    nfcp_monitor_test_clear(a);
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 1500);
    rtos_delay(2);
    ASSERT_EQ(1, a->count);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 1, 100, 0, 15));
    *nfcp_monitor_test_n = 0;
    nfcp_monitor_test_trigger(nfcp_monitor_test_slow, 15);
    rtos_delay(2);
    ASSERT_EQ(2, a->count);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 1, 1, 1, 0, 15));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/**
 * The ring of 32 samples holds 31: the samples of a frame are consecutive, and a gap starts a new frame
 *
 * @verifies nffwmgt-val-2@1
 */
TEST nfcp_monitor_test_gap(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    int at = 0;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_stream(a, 2, 1, "fast", 1));
    nfcp_monitor_test_clear(a);
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 100);
    rtos_delay(5);
    /* Sample 30 waits for a frame to fill; samples 31 to 99 are lost */
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 14);
    rtos_delay(80);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 2, 1, 1, 0, 15));
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 2, 1, 1, 15, 15));
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 2, 1, 1, 30, 1));
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 2, 1, 1, 100, 14));
    ASSERT_EQ(NULL, nfcp_monitor_test_next_frame(a, &at));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/**
 * A START sent anew, with a new sequence number, leaves the stream as it is; OPEN and START begin a new one
 *
 * @verifies nffwmgt-val-3@1
 */
TEST nfcp_monitor_test_repeated_start(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    int at = 0;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_stream(a, 0, 1, "fast", 2));
    nfcp_monitor_test_clear(a);
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 7);
    CHECK_CALL(nfcp_monitor_test_start(a, 0, 2, NFCP_STATUS_OK));
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 13);
    rtos_delay(5);
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 2, 1, 0, 10));
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 2, 1, 10, 10));

    /* 4 samples wait at the OPEN, which drops them */
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 4);
    CHECK_CALL(nfcp_monitor_test_stream(a, 0, 1, "slow", 1));
    nfcp_monitor_test_clear(a);
    nfcp_monitor_test_trigger(nfcp_monitor_test_slow, 15);
    rtos_delay(5);
    at = 0;
    CHECK_CALL(nfcp_monitor_test_frame(nfcp_monitor_test_next_frame(a, &at), 0, 1, 1, 0, 15));
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/*
 * No frame follows the reply to STOP, nor the abort sequence at the end of a session, also when they arrive while a
 * frame is in transmission and more samples wait
 */
TEST nfcp_monitor_test_stop_in_transmission(
    bool session_end)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    int round;
    int last;
    int i;

    for (round = 0; round < 12; round++) {
        CHECK_CALL(nfcp_monitor_test_session(a, (uint8_t) (1 + round)));
        CHECK_CALL(nfcp_monitor_test_stream(a, 0, 1, "fast", 2));
        nfcp_monitor_test_clear(a);
        a->stall = 3;
        nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 100);
        /* Into the first frames, up to the point where the transmission of one blocks */
        rtos_delay((rtos_tick_t) round);
        while (!a->stalled) {
            rtos_yield();
        }
        if (session_end) {
            CHECK_CALL(nfcp_monitor_test_session(a, 0));
            for (last = 0; last < a->count && a->packets[last].len != NFCP_MONITOR_TEST_ABORT; last++) {
            }
            ASSERT(last < a->count);
        } else {
            if (round % 2 == 1) {
                /* The stop alone waits for the frame, before the reply waits for the transmission */
                ASSERT_EQ(NFCP_STATUS_OK, nfcp_monitor_stop(nfcp_monitor_get_by_index(0), &a->nfcp));
                ASSERT_FALSE(a->stalled);
            }
            CHECK_CALL(nfcp_monitor_test_stop(a, 0, NFCP_STATUS_OK));
            last = nfcp_monitor_test_resp_at;
        }
        a->stall = 0;
        nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 100);
        rtos_delay(60);
        /* The frame in transmission is sent before, and the samples behind it are not */
        ASSERT_GTE(last, 1);
        ASSERT_GT(10, nfcp_monitor_test_frame_count(a, 0));
        ASSERT_EQ(0, nfcp_monitor_test_frame_count(a, last));
        for (i = 0; i < last; i++) {
            ASSERT_EQ(NFCP_CLS_MONITOR << 2, a->packets[i].data[0]);
        }
        CHECK_CALL(nfcp_monitor_test_session(a, 0));
    }
    PASS();
}

/**
 * With more samples than the link carries, a frame always waits; the requests get through all the same. The samples come
 * with the packets, and the limit counts frames: neither depends on the time that a busy host takes
 *
 * @verifies nffwmgt-val-2@1
 */
TEST nfcp_monitor_test_overload(
    void)
{
    nfcp_monitor_test_link_t *a = &nfcp_monitor_test_a;
    const nfcp_monitor_test_packet_t *frame;
    uint32_t next = 0;
    uint32_t first;
    int sent;
    bool gap = false;
    int at = 0;
    int i;

    CHECK_CALL(nfcp_monitor_test_session(a, 1));
    CHECK_CALL(nfcp_monitor_test_stream(a, 2, 1, "fast", 1));
    nfcp_monitor_test_clear(a);
    a->stall = 1;
    a->packet_runs = 60;
    nfcp_monitor_test_trigger(nfcp_monitor_test_fast, 60);
    while (nfcp_monitor_test_frame_count(a, 0) < 10) {
        rtos_delay(1);
    }
    for (i = 0; i < 10; i++) {
        sent = nfcp_monitor_test_frame_count(a, 0);
        CHECK_CALL(nfcp_monitor_test_list(a, 0, NFCP_STATUS_OK));
        CHECK_CALL(nfcp_monitor_test_start(a, 2, 1, NFCP_STATUS_OK));
        ASSERT_GT(20, nfcp_monitor_test_frame_count(a, 0) - sent);
    }
    sent = nfcp_monitor_test_frame_count(a, 0);
    CHECK_CALL(nfcp_monitor_test_stop(a, 2, NFCP_STATUS_OK));
    ASSERT_GT(20, nfcp_monitor_test_frame_count(a, 0) - sent);
    a->stall = 0;
    a->packet_runs = 0;

    /* The host sees every loss: the numbers of the frames only grow, with gaps between frames */
    while ((frame = nfcp_monitor_test_next_frame(a, &at)) != NULL) {
        first = nfcp_monitor_test_get_u32(&frame->data[3]);
        ASSERT_GTE(first, next);
        gap = gap || first > next;
        CHECK_CALL(nfcp_monitor_test_frame(frame, 2, 1, 1, first, (uint32_t) (frame->len - 7) / 8));
        next = first + (uint32_t) (frame->len - 7) / 8;
    }
    ASSERT(gap);
    CHECK_CALL(nfcp_monitor_test_session(a, 0));
    PASS();
}

/* Lines that the module rejects, with the reason of the load stop */
typedef struct {
    const char *name;
    const char *args;
    const char *reason;
} nfcp_monitor_test_line_t;

static const nfcp_monitor_test_line_t nfcp_monitor_test_lines[] = {
    {"channels_0", "0 8192", "Channels 0, 1<=x<=29"},
    {"channels_30", "30 8192", "Channels 30, 1<=x<=29"},
    {"channels_negative", "-1 8192", "Channels -1, 1<=x<=29"},
    {"buffer_small", "4 767", "Buffer 767, min 768"},
    {"buffer_negative", "1 -4", "Buffer -4, min 384"},
};

TEST nfcp_monitor_test_bad_line(
    const nfcp_monitor_test_line_t *line)
{
    uint8_t count = nfcp_monitor_get_count();
    char cfg[128];

    snprintf(cfg, sizeof(cfg), "begin bad 0.1\nmod m monitor %s\nend bad\n", line->args);
    ASSERT_EQ(-1, test_disk_load(cfg, strlen(cfg)));
    ASSERT_STR_EQ(line->reason, identity_get_load_reason());
    ASSERT_EQ(count, nfcp_monitor_get_count());
    PASS();
}

/* Frees the monitors that a failed test leaves in use */
static void nfcp_monitor_test_teardown(
    void *storage)
{
    nfcp_monitor_test_a.stall = 0;
    nfcp_monitor_test_a.packet_runs = 0;
    /* Not nfcp_monitor_test_session(), whose checks would replace the message of the failed one */
    nfcp_monitor_test_call(&nfcp_monitor_test_a, &nfcp_cls_mgmt, NFCP_CLS_MGMT_OP_SESSION_ID, "\0\0\0", 4);
    nfcp_monitor_test_call(&nfcp_monitor_test_b, &nfcp_cls_mgmt, NFCP_CLS_MGMT_OP_SESSION_ID, "\0\0\0", 4);
    nfcp_monitor_test_clear(&nfcp_monitor_test_a);
    nfcp_monitor_test_clear(&nfcp_monitor_test_b);
}

SUITE(nfcp_monitor_test_class)
{
    SET_TEARDOWN(nfcp_monitor_test_teardown, NULL);
    RUN_TEST(nfcp_monitor_test_list_entries);
    RUN_TEST(nfcp_monitor_test_ops);
    RUN_TEST(nfcp_monitor_test_loading);
    RUN_TEST(nfcp_monitor_test_invalid);
    RUN_TEST(nfcp_monitor_test_no_session);
    RUN_TEST(nfcp_monitor_test_open_status);
    RUN_TEST(nfcp_monitor_test_channel_status);
    RUN_TEST(nfcp_monitor_test_start_status);
    RUN_TEST(nfcp_monitor_test_stop_status);
    RUN_TEST(nfcp_monitor_test_two_links);
}

SUITE(nfcp_monitor_test_streams)
{
    SET_TEARDOWN(nfcp_monitor_test_teardown, NULL);
    RUN_TEST(nfcp_monitor_test_frames);
    RUN_TEST(nfcp_monitor_test_values);
    RUN_TEST(nfcp_monitor_test_two_monitors);
    RUN_TEST(nfcp_monitor_test_gap);
    RUN_TEST(nfcp_monitor_test_repeated_start);
    greatest_set_test_suffix("stop");
    RUN_TEST1(nfcp_monitor_test_stop_in_transmission, false);
    greatest_set_test_suffix("session_end");
    RUN_TEST1(nfcp_monitor_test_stop_in_transmission, true);
    RUN_TEST(nfcp_monitor_test_overload);
}

/* Last: each load replaces the outputs and parameters of the one before */
SUITE(nfcp_monitor_test_config)
{
    size_t i;

    for (i = 0; i < sizeof(nfcp_monitor_test_lines) / sizeof(nfcp_monitor_test_lines[0]); i++) {
        greatest_set_test_suffix(nfcp_monitor_test_lines[i].name);
        RUN_TEST1(nfcp_monitor_test_bad_line, &nfcp_monitor_test_lines[i]);
    }
}

GREATEST_MAIN_DEFS();

static void nfcp_monitor_test_link_init(
    nfcp_monitor_test_link_t *link)
{
    link->serial.tx_write = nfcp_monitor_test_tx_write;
    link->serial.tx_wait_done = nfcp_monitor_test_tx_wait_done;
    link->nfcp.if_ser = IF_SERIAL(test_if_handle(&link->serial.header, PP_SERIAL));
    link->nfcp.prohibit_write = &nfcp_monitor_test_prohibit_write;
    RTOS_ASSERT(rtos_recursive_mutex_init(&link->nfcp.tx_mutex) == 0);
    /* The end of a session resets every class */
    test_nfcp_init_class(&link->nfcp, &nfcp_cls_mgmt, sizeof(nfcp_cls_mgmt_t));
    test_nfcp_init_class(&link->nfcp, &nfcp_cls_file, sizeof(nfcp_cls_file_t));
    test_nfcp_init_class(&link->nfcp, &nfcp_cls_monitor, 0);
    test_nfcp_init_class(&link->nfcp, &nfcp_cls_sim, sizeof(nfcp_cls_sim_t));
}

static void nfcp_monitor_test_task(
    void *storage)
{
    if (!test_disk_start() || test_disk_load(nfcp_monitor_test_cfg, strlen(nfcp_monitor_test_cfg)) < 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    nfcp_monitor_test_fast = sc_get("fast");
    nfcp_monitor_test_slow = sc_get("slow");
    nfcp_monitor_test_n = param_get_value_ptr(param_get("n"));
    static RTOS_TASK_MEMORY(RTOS_TASK_STACK_WORDS(NFCP_MONITOR_TEST_BURST_TASK)) nfcp_monitor_test_burst_memory;
    rtos_task_create_system(
        &nfcp_monitor_test_burst_task,
        &nfcp_monitor_test_burst_memory.tcb,
        nfcp_monitor_test_burst_memory.stack,
        nfcp_monitor_test_burst,
        NULL,
        NFCP_MONITOR_TEST_BURST_TASK);
    nfcp_monitor_test_link_init(&nfcp_monitor_test_a);
    nfcp_monitor_test_link_init(&nfcp_monitor_test_b);

    RUN_SUITE(nfcp_monitor_test_class);
    RUN_SUITE(nfcp_monitor_test_streams);
    RUN_SUITE(nfcp_monitor_test_config);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    static RTOS_TASK_STACK_MODULE(NFCP) stack;

    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    if (RTOS_TASK_MODULE(NFCP, "test", NULL, &stack, nfcp_monitor_test_task, NULL) < 0) {
        return EXIT_FAILURE;
    }
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
