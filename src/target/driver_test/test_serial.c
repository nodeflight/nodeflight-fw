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
 * test_serial - runs transfers on a serial port for the scripts tools/board/serial_line_tests.py and serial_loop_tests.py
 *
 * One run configures the port, sends or receives the pattern of test_serial_pattern(), or both at once, and sets the
 * outputs. The script sets the parameters of the run and then its number, which starts it. Only the functions of
 * if_serial_*() are used, so the module tests each driver of a serial port.
 *
 *   mod <name> test_serial <port> <schedule> <run> <mode> <rate> <flags> <bytes> <wait>
 */

#include "core/config.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "integration/rtos_time.h"
#include "target/driver_test/call_time.h"
#include "target/driver_test/test_serial_md.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Not in integration/sys_allocation.h, which has the tasks of the firmware. Below the watchdog and USB: at a high rate,
 * a read does not wait for as long as the other end sends. The measured calls raise the priority themselves
 */
#define SYS_ALLOCATION_MD_TEST_SERIAL "test_serial", 256, 3

/* Time between two looks at the number of the run */
#define TEST_SERIAL_POLL_MS 10

/* The buffers of the port. A later configure cannot change them: the memory comes from the load */
#define TEST_SERIAL_TX_BUF_SIZE 128
#define TEST_SERIAL_RX_BUF_SIZE 512

/* Above the TX buffer and no multiple of it, so a write has to wait for the port */
#define TEST_SERIAL_CHUNK_SIZE 200

/* Of the run before the first one */
#define TEST_SERIAL_LOAD_RATE 115200

#define TEST_SERIAL_DELIMITER '\n'

/* A reception ends with a pause: the first byte takes the time of the script to see that the run is ready */
#define TEST_SERIAL_FIRST_MS 2000
#define TEST_SERIAL_PAUSE_MS 200
#define TEST_SERIAL_READ_MS  20

/* Longer than the buffers take at the lowest rate */
#define TEST_SERIAL_DRAIN_MS 2000

/* The bits of the parameter mode */
#define TEST_SERIAL_MODE_SEND    0x1
#define TEST_SERIAL_MODE_RECEIVE 0x2
#define TEST_SERIAL_MODE_FULL    0x4

/* From the last byte to the read of a full buffer: no interrupt of the port is left */
#define TEST_SERIAL_QUIET_MS 20

typedef struct test_serial_s {
    if_serial_handle_t port;
    sc_handle_t schedule;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(TEST_SERIAL) task_stack;

    const int32_t *run;
    const int32_t *mode;
    const int32_t *rate;
    const int32_t *flags;
    const int32_t *bytes;
    const int32_t *wait;

    /* Outputs */
    int32_t ready;
    int32_t done;
    int32_t status;
    int32_t sent;
    int32_t received;
    int32_t wrong;
    int32_t bad_reads;
    int32_t time_us;
    int32_t write_us;
    int32_t read_us;

    uint8_t buf[TEST_SERIAL_RX_BUF_SIZE];
} test_serial_t;

static void test_serial_task(void *storage);

MD_STORAGE(test_serial, test_serial_t);

/**
 * Returns byte i of the sequence, which repeats after more bytes than a transfer has
 */
static uint8_t test_serial_pattern(
    uint32_t i)
{
    return (uint8_t) (i * 167 + (i >> 8) * 59 + (i >> 16) * 13);
}

static int test_serial_configure(
    test_serial_t *test,
    int32_t rate,
    int32_t flags,
    uint16_t rx_buf_size)
{
    return if_serial_configure(
        test->port,
        &(const if_serial_cf_t) {
            .baudrate = (uint32_t) rate,
            .tx_buf_size = TEST_SERIAL_TX_BUF_SIZE,
            .rx_buf_size = rx_buf_size,
            .flags = (uint32_t) flags,
            .frame_delimiter = TEST_SERIAL_DELIMITER,
            .storage = test,
        });
}

int test_serial_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_serial_t *test = storage;
    sc_t *sched = args[TEST_SERIAL_ARG_SCHEDULE].sched;

    test->port = IF_SERIAL(args[TEST_SERIAL_ARG_SERIAL].iface);
    test->schedule = sc_get_handle(sched);
    if (sc_configure_source(sched, 1.0f / TEST_SERIAL_RATE_SCHEDULE) != 0) {
        return -1;
    }
    /* Allocates the buffers of both directions */
    if (test_serial_configure(test, TEST_SERIAL_LOAD_RATE, 0, TEST_SERIAL_RX_BUF_SIZE) != 0) {
        cf_error("Cannot configure serial port");
        return -1;
    }
    if (lk_register(
            md,
            name,
            &test->ready,
            &test->done,
            &test->status,
            &test->sent,
            &test->received,
            &test->wrong,
            &test->bad_reads,
            &test->time_us,
            &test->write_us,
            &test->read_us) < 0) {
        return -1;
    }
    if (lk_request(args[TEST_SERIAL_ARG_RUN].name, LK_TYPE_INT, (const void **) &test->run) < 0 ||
        lk_request(args[TEST_SERIAL_ARG_MODE].name, LK_TYPE_INT, (const void **) &test->mode) < 0 ||
        lk_request(args[TEST_SERIAL_ARG_RATE].name, LK_TYPE_INT, (const void **) &test->rate) < 0 ||
        lk_request(args[TEST_SERIAL_ARG_FLAGS].name, LK_TYPE_INT, (const void **) &test->flags) < 0 ||
        lk_request(args[TEST_SERIAL_ARG_BYTES].name, LK_TYPE_INT, (const void **) &test->bytes) < 0 ||
        lk_request(args[TEST_SERIAL_ARG_WAIT].name, LK_TYPE_INT, (const void **) &test->wait) < 0) {
        return -1;
    }
    return RTOS_TASK_MODULE(TEST_SERIAL, name, &test->task, &test->task_stack, test_serial_task, test);
}

static void test_serial_max(
    int32_t *max,
    int32_t time)
{
    if (time > *max) {
        *max = time;
    }
}

/**
 * Sends the next bytes of the pattern
 *
 * @return false for a write that fails
 */
static bool test_serial_send(
    test_serial_t *test,
    int32_t bytes)
{
    int32_t count = bytes - test->sent;
    call_time_t call;
    int written;
    int32_t i;

    if (count > TEST_SERIAL_CHUNK_SIZE) {
        count = TEST_SERIAL_CHUNK_SIZE;
    }
    for (i = 0; i < count; i++) {
        test->buf[i] = test_serial_pattern((uint32_t) (test->sent + i));
    }
    call = call_time_start();
    written = if_serial_tx_write(test->port, test->buf, count);
    test_serial_max(&test->write_us, call_time_end(&call));
    if (written != count) {
        return false;
    }
    test->sent += count;
    return true;
}

/**
 * Compares the bytes of a read with the pattern, and counts them
 *
 * @param count result of the read
 */
static void test_serial_take(
    test_serial_t *test,
    bool delimiter,
    int count)
{
    bool bad_read = false;
    int i;

    for (i = 0; i < count; i++) {
        if (test->wrong < 0 && test->buf[i] != test_serial_pattern((uint32_t) (test->received + i))) {
            test->wrong = test->received + i;
        }
        if (delimiter && test->buf[i] == TEST_SERIAL_DELIMITER && i < count - 1) {
            bad_read = true;
        }
    }
    if (count > 0) {
        test->received += count;
        test->bad_reads += bad_read;
    }
}

/**
 * Reads once, and compares the bytes with the pattern
 *
 * Not measured: call_time_start() and call_time_end() take about as long as a byte at 460800 baud on the nRF52840. A
 * loop of measured reads then finds a new byte each time, and ends only when the line pauses.
 *
 * @return true for a read with data
 */
static bool test_serial_receive(
    test_serial_t *test,
    bool delimiter,
    rtos_tick_t timeout)
{
    int count = if_serial_rx_read(test->port, test->buf, TEST_SERIAL_CHUNK_SIZE, timeout);

    test_serial_take(test, delimiter, count);
    return count > 0;
}

/**
 * Receives the bytes that wait in the port
 *
 * Ends after a full buffer: where a read takes longer than a byte, each one finds new data for as long as the other end
 * sends, and the next write would wait for that.
 */
static void test_serial_receive_waiting(
    test_serial_t *test,
    bool delimiter)
{
    int32_t end = test->received + TEST_SERIAL_RX_BUF_SIZE;

    while (test->received < end && test_serial_receive(test, delimiter, 0)) {
    }
}

/**
 * Reads a full buffer, and measures the read
 */
static void test_serial_receive_full(
    test_serial_t *test,
    bool delimiter)
{
    call_time_t call = call_time_start();
    int count = if_serial_rx_read(test->port, test->buf, TEST_SERIAL_RX_BUF_SIZE, 0);

    test->read_us = call_time_end(&call);
    test_serial_take(test, delimiter, count);
}

/**
 * Receives until the line pauses
 *
 * @param start of the transfer, which the first byte sets if nothing was sent
 */
static void test_serial_receive_rest(
    test_serial_t *test,
    bool delimiter,
    uint32_t start)
{
    rtos_tick_t last = rtos_tick_count();
    rtos_tick_t limit;

    for (;;) {
        if (test_serial_receive(test, delimiter, rtos_ms_to_ticks(TEST_SERIAL_READ_MS))) {
            last = rtos_tick_count();
            if (test->time_us == 0 && test->sent == 0) {
                start = rtos_time_us();
            }
            test->time_us = (int32_t) (rtos_time_us() - start);
        } else {
            limit = rtos_ms_to_ticks(test->received == 0 ? TEST_SERIAL_FIRST_MS : TEST_SERIAL_PAUSE_MS);
            if (rtos_tick_count() - last >= limit) {
                return;
            }
        }
    }
}

static void test_serial_transfer(
    test_serial_t *test,
    int32_t run)
{
    int32_t bytes = *test->bytes;
    bool send = (*test->mode & TEST_SERIAL_MODE_SEND) != 0;
    bool receive = (*test->mode & TEST_SERIAL_MODE_RECEIVE) != 0;
    bool full = (*test->mode & TEST_SERIAL_MODE_FULL) != 0;
    bool delimiter = (*test->flags & IF_SERIAL_HAS_FRAME_DELIMITER) != 0;
    uint32_t start;

    test->sent = 0;
    test->received = 0;
    test->wrong = -1;
    test->bad_reads = 0;
    test->time_us = 0;
    test->write_us = 0;
    test->read_us = 0;
    /* A port that refuses stays as it was, so the transfer shows if it does */
    test->status = test_serial_configure(test, *test->rate, *test->flags, receive ? TEST_SERIAL_RX_BUF_SIZE : 0);
    if (receive) {
        /* A change of the levels or of the rate can arrive as a byte */
        rtos_delay(rtos_ms_to_ticks(TEST_SERIAL_POLL_MS));
        while (if_serial_rx_read(test->port, test->buf, TEST_SERIAL_CHUNK_SIZE, 0) > 0) {
        }
    }
    test->ready = run;
    sc_trigger_handle(test->schedule);
    rtos_delay(rtos_ms_to_ticks(*test->wait));

    start = rtos_time_us();
    if (send) {
        while (test->sent < bytes && test_serial_send(test, bytes)) {
            if (receive && !full) {
                test_serial_receive_waiting(test, delimiter);
            }
        }
        if_serial_tx_wait_done(test->port, rtos_ms_to_ticks(TEST_SERIAL_DRAIN_MS));
        test->time_us = (int32_t) (rtos_time_us() - start);
    }
    if (full) {
        rtos_delay(rtos_ms_to_ticks(TEST_SERIAL_QUIET_MS));
        test_serial_receive_full(test, delimiter);
    }
    if (receive) {
        test_serial_receive_rest(test, delimiter, start);
    }
}

static void test_serial_task(
    void *storage)
{
    test_serial_t *test = storage;
    int32_t run;

    for (;;) {
        run = *test->run;
        if (run != test->done) {
            test_serial_transfer(test, run);
            test->done = run;
        }
        /* Only here and when a run is ready: a monitor of the schedule sees no output that changes */
        sc_trigger_handle(test->schedule);
        rtos_delay(rtos_ms_to_ticks(TEST_SERIAL_POLL_MS));
    }
}
