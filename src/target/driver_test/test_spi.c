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
 * test_spi - runs transfers on an SPI bus for the scripts tools/board/spi_*_tests.py
 *
 * One run configures the bus, makes a number of equal transfers, compares what it receives, and sets the outputs. The
 * script sets the parameters of the run and then its number, which starts it. Only the functions of if_spi_*() and
 * if_gpio_*() are used, so the module tests each driver of an SPI bus.
 *
 *   mod <name> test_spi <spi> <cs> <schedule> <size> <run> <mode> <rate> <bytes> <source> <first> <expect> <select> \
 *       <count>
 */

#include "core/interface_types.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "integration/rtos_time.h"
#include "target/driver_test/test_spi_md.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Not in integration/sys_allocation.h, which has the tasks of the firmware. The priority is that of the receivers */
#define SYS_ALLOCATION_MD_TEST_SPI "test_spi", 256, 7

/* Time between two looks at the number of the run */
#define TEST_SPI_POLL_MS 10

/* Bytes after the receive buffer that a transfer leaves as they are */
#define TEST_SPI_GUARD_SIZE 4
#define TEST_SPI_GUARD      0x5a

/* The values of the parameter source, where the sent bytes are */
#define TEST_SPI_SOURCE_NONE  0
#define TEST_SPI_SOURCE_RAM   1
#define TEST_SPI_SOURCE_FLASH 2

/* The values of the parameter expect, what comes back */
#define TEST_SPI_EXPECT_NOTHING  0 /* No receive buffer */
#define TEST_SPI_EXPECT_SENT     1
#define TEST_SPI_EXPECT_ONES     2
#define TEST_SPI_EXPECT_ANYTHING 3

/* The values of the parameter select: those of if_spi_cs_t, and this one */
#define TEST_SPI_SELECT_KEEP_RELEASE 3

/* The result of a run whose transfer does not fit */
#define TEST_SPI_STATUS_SIZE -2

typedef struct test_spi_s {
    if_spi_handle_t spi;
    if_gpio_handle_t cs;
    sc_handle_t schedule;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(TEST_SPI) task_stack;

    const int32_t *run;
    const int32_t *mode;
    const int32_t *rate;
    const int32_t *bytes;
    const int32_t *source;
    const int32_t *first;
    const int32_t *expect;
    const int32_t *select;
    const int32_t *count;

    /* Outputs */
    int32_t done;
    int32_t status;
    int32_t failed;
    int32_t wrong;
    int32_t beyond;
    int32_t second;
    int32_t changes;
    int32_t cs_level;
    int32_t time_us;
    int32_t longest_us;

    uint8_t *buf;
    int32_t size;
} test_spi_t;

/* One transfer, from the parameters of the run */
typedef struct test_spi_transfer_s {
    int32_t bytes;
    int32_t expect;
    if_spi_cs_t cs;
    bool release;
    const uint8_t *tx;
    /* NULL without reception */
    uint8_t *rx;
} test_spi_transfer_t;

static void test_spi_task(void *storage);

MD_STORAGE(test_spi, test_spi_t);

#define TEST_SPI_PATTERN(_i) ((uint8_t) ((_i) * 167u + ((_i) >> 8) * 59u + ((_i) >> 16) * 13u))
#define TEST_SPI_4(_i) \
    TEST_SPI_PATTERN(_i), TEST_SPI_PATTERN(_i + 1u), TEST_SPI_PATTERN(_i + 2u), TEST_SPI_PATTERN(_i + 3u)
#define TEST_SPI_16(_i) TEST_SPI_4(_i), TEST_SPI_4(_i + 4u), TEST_SPI_4(_i + 8u), TEST_SPI_4(_i + 12u)
#define TEST_SPI_64(_i) TEST_SPI_16(_i), TEST_SPI_16(_i + 16u), TEST_SPI_16(_i + 32u), TEST_SPI_16(_i + 48u)

/* The start of the sequence, more than a driver copies at once */
static const uint8_t test_spi_flash[] = {TEST_SPI_64(0u), TEST_SPI_64(64u), TEST_SPI_64(128u), TEST_SPI_64(192u)};

int test_spi_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_spi_t *test = storage;
    sc_t *sched = args[TEST_SPI_ARG_SCHEDULE].sched;

    test->spi = IF_SPI(args[TEST_SPI_ARG_SPI].iface);
    test->cs = IF_GPIO(args[TEST_SPI_ARG_CS].iface);
    test->schedule = sc_get_handle(sched);
    if (sc_configure_source(sched, 1.0f / TEST_SPI_RATE_SCHEDULE) != 0) {
        return -1;
    }
    test->size = args[TEST_SPI_ARG_SIZE].const_int;
    if (rtos_alloc_stage((void **) &test->buf, (size_t) test->size) < 0) {
        return -1;
    }
    if (lk_register(
            md,
            name,
            &test->done,
            &test->status,
            &test->failed,
            &test->wrong,
            &test->beyond,
            &test->second,
            &test->changes,
            &test->cs_level,
            &test->time_us,
            &test->longest_us) < 0) {
        return -1;
    }
    if (lk_request(args[TEST_SPI_ARG_RUN].name, LK_TYPE_INT, (const void **) &test->run) < 0 ||
        lk_request(args[TEST_SPI_ARG_MODE].name, LK_TYPE_INT, (const void **) &test->mode) < 0 ||
        lk_request(args[TEST_SPI_ARG_RATE].name, LK_TYPE_INT, (const void **) &test->rate) < 0 ||
        lk_request(args[TEST_SPI_ARG_BYTES].name, LK_TYPE_INT, (const void **) &test->bytes) < 0 ||
        lk_request(args[TEST_SPI_ARG_SOURCE].name, LK_TYPE_INT, (const void **) &test->source) < 0 ||
        lk_request(args[TEST_SPI_ARG_FIRST].name, LK_TYPE_INT, (const void **) &test->first) < 0 ||
        lk_request(args[TEST_SPI_ARG_EXPECT].name, LK_TYPE_INT, (const void **) &test->expect) < 0 ||
        lk_request(args[TEST_SPI_ARG_SELECT].name, LK_TYPE_INT, (const void **) &test->select) < 0 ||
        lk_request(args[TEST_SPI_ARG_COUNT].name, LK_TYPE_INT, (const void **) &test->count) < 0) {
        return -1;
    }
    return RTOS_TASK_MODULE(TEST_SPI, name, &test->task, &test->task_stack, test_spi_task, test);
}

/**
 * Takes the transfer from the parameters, and writes the sent bytes
 *
 * @return false for one that does not fit
 */
static bool test_spi_prepare(
    test_spi_t *test,
    test_spi_transfer_t *transfer)
{
    int32_t bytes = *test->bytes;
    int32_t source = *test->source;
    int32_t select = *test->select;
    int32_t used = (source == TEST_SPI_SOURCE_RAM) ? bytes : 0;
    int32_t i;

    *transfer = (test_spi_transfer_t) {
        .bytes = bytes,
        .expect = *test->expect,
        .cs = (select == TEST_SPI_SELECT_KEEP_RELEASE) ? SPI_CS_KEEP : (if_spi_cs_t) select,
        .release = select == TEST_SPI_SELECT_KEEP_RELEASE,
    };
    if (source == TEST_SPI_SOURCE_FLASH) {
        if (bytes > (int32_t) sizeof(test_spi_flash)) {
            return false;
        }
        transfer->tx = test_spi_flash;
    }
    if (transfer->expect != TEST_SPI_EXPECT_NOTHING) {
        transfer->rx = &test->buf[used];
        used += bytes + TEST_SPI_GUARD_SIZE;
    }
    if (used > test->size) {
        return false;
    }
    if (source == TEST_SPI_SOURCE_RAM) {
        for (i = 0; i < bytes; i++) {
            test->buf[i] = TEST_SPI_PATTERN((uint32_t) i);
        }
        if (*test->first >= 0) {
            test->buf[0] = (uint8_t) *test->first;
        }
        transfer->tx = test->buf;
    }
    return true;
}

static uint8_t test_spi_expected(
    const test_spi_transfer_t *transfer,
    int32_t i)
{
    return (transfer->expect == TEST_SPI_EXPECT_SENT && transfer->tx != NULL) ? transfer->tx[i] : 0xff;
}

static void test_spi_compare(
    test_spi_t *test,
    const test_spi_transfer_t *transfer,
    bool is_first)
{
    const uint8_t *rx = transfer->rx;
    int32_t i;

    for (i = 0; test->wrong < 0 && transfer->expect != TEST_SPI_EXPECT_ANYTHING && i < transfer->bytes; i++) {
        if (rx[i] != test_spi_expected(transfer, i)) {
            test->wrong = i;
        }
    }
    for (i = 0; i < TEST_SPI_GUARD_SIZE; i++) {
        test->beyond += rx[transfer->bytes + i] != TEST_SPI_GUARD;
    }
    if (transfer->bytes >= 2) {
        test->changes += !is_first && test->second != rx[1];
        test->second = rx[1];
    }
}

static void test_spi_transfers(
    test_spi_t *test)
{
    test_spi_transfer_t transfer;
    int32_t count = *test->count;
    uint32_t start;
    int32_t time;
    int status;
    int32_t n;
    int32_t i;

    test->failed = 0;
    test->wrong = -1;
    test->beyond = 0;
    test->second = -1;
    test->changes = 0;
    test->cs_level = -1;
    test->time_us = 0;
    test->longest_us = 0;
    if (!test_spi_prepare(test, &transfer)) {
        test->status = TEST_SPI_STATUS_SIZE;
        return;
    }
    test->status = if_spi_configure(
        test->spi,
        &(const if_spi_cf_t) {
            .max_baud_rate = (uint32_t) *test->rate,
            .mode = (if_spi_mode_t) *test->mode,
            .cs = test->cs,
        });
    if (test->status != 0) {
        return;
    }
    for (n = 0; n < count; n++) {
        if (transfer.rx != NULL) {
            /* No byte has the right value before it is received */
            for (i = 0; i < transfer.bytes; i++) {
                transfer.rx[i] = (uint8_t) ~test_spi_expected(&transfer, i);
            }
            for (i = 0; i < TEST_SPI_GUARD_SIZE; i++) {
                transfer.rx[transfer.bytes + i] = TEST_SPI_GUARD;
            }
        }
        start = rtos_time_us();
        status = if_spi_transfer(test->spi, transfer.tx, transfer.rx, transfer.bytes, transfer.cs);
        time = (int32_t) (rtos_time_us() - start);
        test->time_us += time;
        if (time > test->longest_us) {
            test->longest_us = time;
        }
        if (status != 0) {
            /* The content of the buffer is undefined */
            test->failed++;
        } else if (transfer.rx != NULL) {
            test_spi_compare(test, &transfer, n == 0);
        }
        if (transfer.release) {
            if_spi_release(test->spi);
        }
    }
    test->cs_level = if_gpio_get_value(test->cs);
    /* The next run starts with a device that is not selected */
    if_spi_release(test->spi);
}

static void test_spi_task(
    void *storage)
{
    test_spi_t *test = storage;
    int32_t run;

    for (;;) {
        run = *test->run;
        if (run != test->done) {
            test_spi_transfers(test);
            test->done = run;
        }
        /* Only here: a monitor of the schedule sees no output that changes */
        sc_trigger_handle(test->schedule);
        rtos_delay(rtos_ms_to_ticks(TEST_SPI_POLL_MS));
    }
}
