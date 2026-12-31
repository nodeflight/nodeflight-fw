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
 * Checks the handlers of the class SIM on a loaded simulation, with every status of docs/nfcp-specification.md section
 * 7.7: the state, a run with its REACHED, a request repeated and sent anew, requests during a run, and the end of the session in a
 * run. The packets go through the real transmission of nfcp.c to a serial port that keeps them. tools/sim_tests.py
 * checks the class on the socket of a process.
 */

#include "management/nfcp/test/test_nfcp.h"
#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_cls_file.h"
#include "management/nfcp/nfcp_cls_mgmt.h"
#include "management/nfcp/nfcp_cls_monitor.h"
#include "management/nfcp/nfcp_cls_sim.h"
#include "management/nfcp/nfcp_frame.h"
#include "simulation/sim.h"

#include "core/identity.h"
#include "core/link.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char nfcp_sim_test_cfg[] = "begin sim 0.1\n"
                                        "sch ctrl 1\n"
                                        "mod - sch_sim ctrl 1000\n"
                                        "mod in sim_in_f ctrl setpoint\n"
                                        "mod sw sim_in_b ctrl arm\n"
                                        "end sim\n";

#define NFCP_SIM_TEST_PACKETS 64

typedef struct {
    int len;
    uint8_t data[NFCP_PACKET_BUFFER_SIZE];
} nfcp_sim_test_packet_t;

static nfcp_sim_test_packet_t nfcp_sim_test_packets[NFCP_SIM_TEST_PACKETS];
static volatile int nfcp_sim_test_count;

static nfcp_t nfcp_sim_test_nfcp;
static if_serial_t nfcp_sim_test_serial;
static uint8_t nfcp_sim_test_seq;

/* The payload of the last response, from the status byte on, and its position in the packets */
static const uint8_t *nfcp_sim_test_resp;
static int nfcp_sim_test_resp_len;
static int nfcp_sim_test_resp_at;

static int nfcp_sim_test_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    nfcp_sim_test_packet_t *packet = &nfcp_sim_test_packets[nfcp_sim_test_count];

    if (nfcp_sim_test_count < NFCP_SIM_TEST_PACKETS) {
        memcpy(packet->data, buf, (size_t) bytes);
        packet->len = nfcp_frame_decode(packet->data, bytes);
        nfcp_sim_test_count++;
    }
    return bytes;
}

/**
 * Runs the handler of a request, finds its response, and checks the status; a status other than OK is alone
 */
static enum greatest_test_res nfcp_sim_test_request(
    const nfcp_cls_t *cls,
    uint8_t op,
    const char *payload,
    int payload_len)
{
    uint8_t req[NFCP_PACKET_BUFFER_SIZE];
    int i;

    nfcp_sim_test_count = 0;
    nfcp_sim_test_seq++;
    memcpy(req, payload, (size_t) payload_len);
    cls->ops[op].handler(
        &nfcp_sim_test_nfcp, nfcp_sim_test_nfcp.class_storage[cls->cls_id], true, nfcp_sim_test_seq, req, payload_len);
    for (i = 0; i < nfcp_sim_test_count; i++) {
        const nfcp_sim_test_packet_t *packet = &nfcp_sim_test_packets[i];

        if (packet->len >= NFCP_PKT_HDR_CALL_LEN && packet->data[0] == (cls->cls_id << 2 | 3) &&
            packet->data[1] == op && packet->data[2] == nfcp_sim_test_seq) {
            nfcp_sim_test_resp = &packet->data[NFCP_PKT_HDR_CALL_LEN];
            nfcp_sim_test_resp_len = packet->len - NFCP_PKT_HDR_CALL_LEN;
            nfcp_sim_test_resp_at = i;
            PASS();
        }
    }
    FAILm("No response");
}

static enum greatest_test_res nfcp_sim_test_status(
    uint8_t op,
    const char *payload,
    int payload_len,
    nfcp_status_t status)
{
    CHECK_CALL(nfcp_sim_test_request(&nfcp_cls_sim, op, payload, payload_len));
    ASSERT_GTE(nfcp_sim_test_resp_len, 1);
    ASSERT_EQ_FMT((unsigned) status, (unsigned) nfcp_sim_test_resp[0], "%u");
    if (status != NFCP_STATUS_OK || op != NFCP_CLS_SIM_OP_GET_STATE) {
        ASSERT_EQ(1, nfcp_sim_test_resp_len);
    }
    PASS();
}

static void nfcp_sim_test_put_u64(
    uint8_t *dst,
    uint64_t value)
{
    int i;

    for (i = 0; i < 8; i++) {
        dst[i] = (uint8_t) (value >> (56 - 8 * i));
    }
}

static enum greatest_test_res nfcp_sim_test_run_until(
    uint64_t time_us,
    nfcp_status_t status)
{
    char payload[8];

    nfcp_sim_test_put_u64((uint8_t *) payload, time_us);
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_RUN_UNTIL, payload, sizeof(payload), status));
    PASS();
}

/**
 * Checks the response of GET_STATE
 */
static enum greatest_test_res nfcp_sim_test_state(
    uint64_t time_us,
    uint8_t running)
{
    uint8_t expected[10] = {NFCP_STATUS_OK};

    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_GET_STATE, "", 0, NFCP_STATUS_OK));
    nfcp_sim_test_put_u64(&expected[1], time_us);
    expected[9] = running;
    ASSERT_EQ((int) sizeof(expected), nfcp_sim_test_resp_len);
    ASSERT_MEM_EQ(expected, nfcp_sim_test_resp, sizeof(expected));
    PASS();
}

/**
 * Returns the number of REACHED packets among those sent since the last request, and their last position in at
 */
static int nfcp_sim_test_reached_count(
    uint64_t time_us,
    int *at)
{
    uint8_t expected[10] = {NFCP_CLS_SIM << 2, NFCP_CLS_SIM_OP_REACHED};
    int count = 0;
    int i;

    nfcp_sim_test_put_u64(&expected[2], time_us);
    for (i = 0; i < nfcp_sim_test_count; i++) {
        if (nfcp_sim_test_packets[i].len == sizeof(expected) &&
            memcmp(nfcp_sim_test_packets[i].data, expected, sizeof(expected)) == 0) {
            *at = i;
            count++;
        }
    }
    return count;
}

/**
 * Waits for one REACHED after the response to RUN_UNTIL, and checks that no second one follows
 */
static enum greatest_test_res nfcp_sim_test_reached(
    uint64_t time_us)
{
    int at = -1;
    int i;

    for (i = 0; i < 5000 && nfcp_sim_test_reached_count(time_us, &at) == 0; i++) {
        rtos_delay(1);
    }
    rtos_delay(3);
    ASSERT_EQ(1, nfcp_sim_test_reached_count(time_us, &at));
    ASSERT_LT(nfcp_sim_test_resp_at, at);
    PASS();
}

static enum greatest_test_res nfcp_sim_test_session(
    uint8_t id)
{
    const char payload[4] = {0, 0, 0, (char) id};

    CHECK_CALL(nfcp_sim_test_request(&nfcp_cls_mgmt, NFCP_CLS_MGMT_OP_SESSION_ID, payload, sizeof(payload)));
    ASSERT_EQ(id != 0, nfcp_cls_mgmt_has_session(&nfcp_sim_test_nfcp));
    PASS();
}

/* 1.0 and a name */
#define NFCP_SIM_TEST_INPUT(_name) "\x3f\x80\x00\x00" _name, 4 + sizeof(_name) - 1

/* The last byte of a bool, as a string, and a name */
#define NFCP_SIM_TEST_BOOL(_value, _name) "\0\0\0" _value _name, 4 + sizeof(_name) - 1

TEST nfcp_sim_test_loading(
    void)
{
    identity_init();
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_GET_STATE, "", 0, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_RUN_UNTIL, "", 0, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoint"), NFCP_STATUS_BUSY));
    PASS();
}

/* A configuration without sch_sim and inputs */
TEST nfcp_sim_test_no_simulation(
    void)
{
    identity_load_complete();
    CHECK_CALL(nfcp_sim_test_session(1));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_GET_STATE, "", 0, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_sim_test_run_until(1000, NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoint"), NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_sim_test_session(0));
    PASS();
}

TEST nfcp_sim_test_invalid(
    void)
{
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_GET_STATE, "x", 1, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_RUN_UNTIL, "\0\0\0\0\0\0\0", 7, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_RUN_UNTIL, "\0\0\0\0\0\0\0\0", 9, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, "\0\0\0", 3, NFCP_STATUS_INVALID));
    PASS();
}

/* Without a session: the state and the inputs are open, a run is not */
TEST nfcp_sim_test_no_session(
    void)
{
    CHECK_CALL(nfcp_sim_test_state(0, 0));
    CHECK_CALL(nfcp_sim_test_run_until(1000, NFCP_STATUS_NO_SESSION));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoint"), NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_state(0, 0));
    PASS();
}

TEST nfcp_sim_test_input(
    void)
{
    lk_type_t type;
    const float *out = lk_find("in.out", &type);

    /* An empty name, a shorter and a longer one, one that a 0x00 ends early, and one beyond the longest */
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT(""), NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoin"), NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(
        nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoint2"), NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(
        nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoint\0"), NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(nfcp_sim_test_status(
        NFCP_CLS_SIM_OP_SET_INPUT,
        NFCP_SIM_TEST_INPUT("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"),
        NFCP_STATUS_NOT_FOUND));

    CHECK_CALL(nfcp_sim_test_session(1));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoint"), NFCP_STATUS_OK));
    ASSERT(*out == 0.0f);
    CHECK_CALL(nfcp_sim_test_run_until(1000, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(1000));
    ASSERT(*out == 1.0f);
    CHECK_CALL(nfcp_sim_test_state(1000, 0));
    PASS();
}

/* Each operation sets the inputs of its type only, and a refused value changes nothing */
TEST nfcp_sim_test_input_bool(
    void)
{
    lk_type_t type;
    const float *setpoint = lk_find("in.out", &type);
    const bool *arm = lk_find("sw.out", &type);

    ASSERT_EQ(LK_TYPE_BOOL, type);
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT_BOOL, "\0\0\0", 3, NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_sim_test_status(
        NFCP_CLS_SIM_OP_SET_INPUT_BOOL, NFCP_SIM_TEST_BOOL("\x01", "arm2"), NFCP_STATUS_NOT_FOUND));
    CHECK_CALL(
        nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT_BOOL, NFCP_SIM_TEST_BOOL("\x01", "setpoint"), NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("arm"), NFCP_STATUS_TYPE));
    CHECK_CALL(nfcp_sim_test_run_until(2000, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(2000));
    ASSERT(!*arm);
    ASSERT(*setpoint == 1.0f);

    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT_BOOL, NFCP_SIM_TEST_BOOL("\x01", "arm"), NFCP_STATUS_OK));
    ASSERT(!*arm);
    CHECK_CALL(nfcp_sim_test_run_until(3000, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(3000));
    ASSERT(*arm);

    /* Neither 2 nor a float is a bool: the input stays true */
    CHECK_CALL(
        nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT_BOOL, NFCP_SIM_TEST_BOOL("\x02", "arm"), NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT_BOOL, NFCP_SIM_TEST_INPUT("arm"), NFCP_STATUS_INVALID));
    CHECK_CALL(nfcp_sim_test_run_until(4000, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(4000));
    ASSERT(*arm);

    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT_BOOL, NFCP_SIM_TEST_BOOL("\x00", "arm"), NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_run_until(5000, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(5000));
    ASSERT(!*arm);
    PASS();
}

/* Sent anew after its run, RUN_UNTIL gives OK and REACHED again; an earlier time is out of range */
TEST nfcp_sim_test_repeat(
    void)
{
    sc_timing_t before;
    sc_timing_t after;

    CHECK_CALL(nfcp_sim_test_run_until(50000, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(50000));
    sc_get_timing(sc_get("ctrl"), &before);
    CHECK_CALL(nfcp_sim_test_run_until(50000, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(50000));
    sc_get_timing(sc_get("ctrl"), &after);
    ASSERT_EQ(50, before.runs);
    ASSERT_EQ(before.runs, after.runs);
    CHECK_CALL(nfcp_sim_test_run_until(49999, NFCP_STATUS_RANGE));
    CHECK_CALL(nfcp_sim_test_state(50000, 0));
    PASS();
}

/* A day: long enough for the requests during the run */
#define NFCP_SIM_TEST_DAY 86400000000

TEST nfcp_sim_test_busy(
    void)
{
    int at;
    int i;

    CHECK_CALL(nfcp_sim_test_run_until(NFCP_SIM_TEST_DAY, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_run_until(NFCP_SIM_TEST_DAY, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_sim_test_run_until(0, NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT, NFCP_SIM_TEST_INPUT("setpoint"), NFCP_STATUS_BUSY));
    CHECK_CALL(
        nfcp_sim_test_status(NFCP_CLS_SIM_OP_SET_INPUT_BOOL, NFCP_SIM_TEST_BOOL("\x01", "arm"), NFCP_STATUS_BUSY));
    CHECK_CALL(nfcp_sim_test_status(NFCP_CLS_SIM_OP_GET_STATE, "", 0, NFCP_STATUS_OK));
    ASSERT_EQ(1, nfcp_sim_test_resp[9]);

    /* The end of the session stops the run, and no REACHED follows, in the next session neither */
    CHECK_CALL(nfcp_sim_test_session(2));
    for (i = 0; i < 1000 && sim_is_running(); i++) {
        rtos_delay(1);
    }
    ASSERT(!sim_is_running());
    rtos_delay(5);
    for (i = 0; i < nfcp_sim_test_count; i++) {
        ASSERT(nfcp_sim_test_packets[i].len < 1 || nfcp_sim_test_packets[i].data[0] != NFCP_CLS_SIM << 2);
    }

    /* The new session goes on from there */
    CHECK_CALL(nfcp_sim_test_run_until(sim_get_time_us() + 5000, NFCP_STATUS_OK));
    for (i = 0; i < 1000 && sim_is_running(); i++) {
        rtos_delay(1);
    }
    ASSERT_EQ(1, nfcp_sim_test_reached_count(sim_get_time_us(), &at));
    PASS();
}

/**
 * Handles RUN_UNTIL as the task of the instance does, with the sequence number seq_nr; checks that the response is the
 * first packet, and its status
 */
static enum greatest_test_res nfcp_sim_test_deliver_run_until(
    uint8_t seq_nr,
    uint64_t time_us,
    nfcp_status_t status)
{
    const uint8_t expected[] = {NFCP_CLS_SIM << 2 | 3, NFCP_CLS_SIM_OP_RUN_UNTIL, seq_nr, (uint8_t) status};
    uint8_t *req = nfcp_sim_test_nfcp.rx_buffer;
    int len = nfcp_set_header(req, NFCP_CLS_SIM, NFCP_CLS_SIM_OP_RUN_UNTIL, true, false, seq_nr);

    nfcp_sim_test_put_u64(&req[len], time_us);
    nfcp_sim_test_count = 0;
    nfcp_handle_packet(&nfcp_sim_test_nfcp, len + 8);
    ASSERT_GTE(nfcp_sim_test_count, 1);
    ASSERT_EQ((int) sizeof(expected), nfcp_sim_test_packets[0].len);
    ASSERT_MEM_EQ(expected, nfcp_sim_test_packets[0].data, sizeof(expected));
    nfcp_sim_test_resp_at = 0;
    PASS();
}

/* The same bytes get the stored OK, in the run and after it, and no second REACHED */
TEST nfcp_sim_test_stored_reply(
    void)
{
    const uint64_t until_us = sim_get_time_us() + 10000;
    int at;
    int i;

    CHECK_CALL(nfcp_sim_test_deliver_run_until(1, until_us, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(until_us));
    CHECK_CALL(nfcp_sim_test_deliver_run_until(1, until_us, NFCP_STATUS_OK));
    rtos_delay(5);
    ASSERT_EQ(0, nfcp_sim_test_reached_count(until_us, &at));
    CHECK_CALL(nfcp_sim_test_deliver_run_until(2, until_us, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_reached(until_us));

    CHECK_CALL(nfcp_sim_test_deliver_run_until(3, NFCP_SIM_TEST_DAY, NFCP_STATUS_OK));
    CHECK_CALL(nfcp_sim_test_deliver_run_until(3, NFCP_SIM_TEST_DAY, NFCP_STATUS_OK));
    ASSERT(sim_is_running());
    CHECK_CALL(nfcp_sim_test_deliver_run_until(4, NFCP_SIM_TEST_DAY, NFCP_STATUS_BUSY));
    /* The end of the session stops the run */
    CHECK_CALL(nfcp_sim_test_session(0));
    for (i = 0; i < 1000 && sim_is_running(); i++) {
        rtos_delay(1);
    }
    ASSERT(!sim_is_running());
    PASS();
}

SUITE(nfcp_sim_none)
{
    RUN_TEST(nfcp_sim_test_loading);
    RUN_TEST(nfcp_sim_test_no_simulation);
}

/* In this order: the tests share the simulated time */
SUITE(nfcp_sim_loaded)
{
    RUN_TEST(nfcp_sim_test_invalid);
    RUN_TEST(nfcp_sim_test_no_session);
    RUN_TEST(nfcp_sim_test_input);
    RUN_TEST(nfcp_sim_test_input_bool);
    RUN_TEST(nfcp_sim_test_repeat);
    RUN_TEST(nfcp_sim_test_busy);
    RUN_TEST(nfcp_sim_test_stored_reply);
}

GREATEST_MAIN_DEFS();

static void nfcp_sim_test_task(
    void *storage)
{
    nfcp_t *nfcp = &nfcp_sim_test_nfcp;

    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    nfcp_sim_test_serial.tx_write = nfcp_sim_test_tx_write;
    nfcp->if_ser = IF_SERIAL(test_if_handle(&nfcp_sim_test_serial.header, PP_SERIAL));
    RTOS_ASSERT(rtos_recursive_mutex_init(&nfcp->tx_mutex) == 0);
    /* The end of a session resets every class */
    test_nfcp_init_class(nfcp, &nfcp_cls_mgmt, sizeof(nfcp_cls_mgmt_t));
    test_nfcp_init_class(nfcp, &nfcp_cls_file, sizeof(nfcp_cls_file_t));
    test_nfcp_init_class(nfcp, &nfcp_cls_monitor, 0);
    test_nfcp_init_class(nfcp, &nfcp_cls_sim, sizeof(nfcp_cls_sim_t));

    RUN_SUITE(nfcp_sim_none);
    if (test_disk_load(nfcp_sim_test_cfg, strlen(nfcp_sim_test_cfg)) < 0) {
        fprintf(stderr, "[test error]: Cannot load\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(nfcp_sim_loaded);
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
    if (RTOS_TASK_MODULE(NFCP, "test", NULL, &stack, nfcp_sim_test_task, NULL) < 0) {
        return EXIT_FAILURE;
    }
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
