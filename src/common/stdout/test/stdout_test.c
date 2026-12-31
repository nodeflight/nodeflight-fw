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
 * Checks the lines that the module `stdout` writes, on a serial interface that keeps the last one: the longest task
 * name with the longest log text.
 */

#include "core/config.h"
#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/log.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "common/stdout/stdout_md.h"
#include "fundamentals/math/logic_md.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Time for the log task to write the lines that wait */
#define STDOUT_TEST_WAIT_TICKS 20
/* Longest wait for an event */
#define STDOUT_TEST_LIMIT_TICKS 10000

static char stdout_test_line[256];

static char stdout_test_text[LOG_MAX_LEN + 1];

static int stdout_test_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    return 0;
}

static int stdout_test_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    if (bytes >= (int) sizeof(stdout_test_line)) {
        bytes = sizeof(stdout_test_line) - 1;
    }
    memcpy(stdout_test_line, buf, (size_t) bytes);
    stdout_test_line[bytes] = '\0';
    return 0;
}

static volatile bool stdout_test_hold;
static volatile bool stdout_test_held;
static char stdout_test_lines[3][64];
static volatile int stdout_test_lines_count;

/* Keeps the lines, and holds the log task in the first one, as a slow port does */
static int stdout_test_slow_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    while (stdout_test_hold) {
        stdout_test_held = true;
        rtos_delay(1);
    }
    if (stdout_test_lines_count < 3) {
        snprintf(
            stdout_test_lines[stdout_test_lines_count],
            sizeof(stdout_test_lines[0]),
            "%.*s",
            bytes,
            (const char *) buf);
        stdout_test_lines_count++;
    }
    return 0;
}

/* A port that refuses its configure, and counts what it gets to send */
static int stdout_test_refused_writes;

static int stdout_test_refuse(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    /* As the driver of a UART */
    cf_error("No rate %lu", (unsigned long) config->baudrate);
    return -1;
}

static int stdout_test_refused_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    stdout_test_refused_writes++;
    return -1;
}

static if_serial_t stdout_test_refused = {
    .configure = stdout_test_refuse,
    .tx_write = stdout_test_refused_write,
};

static if_serial_t stdout_test_serial = {
    .configure = stdout_test_configure,
    .tx_write = stdout_test_tx_write,
};

/* Logs from a task with the longest name; a task never returns */
static void stdout_test_writer(
    void *storage)
{
    log_println("%s", stdout_test_text);
    for (;;) {
        rtos_delay(RTOS_WAIT_FOREVER);
    }
}

TEST stdout_test_longest_line(
    void)
{
    static RTOS_TASK_STACK_MODULE(NFCP) stack;
    char expected[sizeof(stdout_test_line)];
    rtos_task_t *writer;

    memset(stdout_test_text, 'x', LOG_MAX_LEN);
    /* The task name is cut to its limit */
    ASSERT_EQ(
        0,
        RTOS_TASK_MODULE(
            NFCP, "an_instance_with_a_name_of_more_than_31_characters", &writer, &stack, stdout_test_writer, NULL));
    ASSERT_EQ(configMAX_TASK_NAME_LEN - 1, strlen(rtos_task_name(writer)));
    rtos_delay(STDOUT_TEST_WAIT_TICKS);

    /* After the time, which has a fixed length in the first 1000 hours */
    snprintf(expected, sizeof(expected), "  %s: %s\n", rtos_task_name(writer), stdout_test_text);
    ASSERT_STR_EQ(expected, &stdout_test_line[strlen("  0:00:00.000")]);
    PASS();
}

/**
 * The load goes on, the error is on the other port, and the refused one gets no line
 *
 * @verifies nffwcom-log-2@1
 */
TEST stdout_test_configure_refused(
    void)
{
    md_arg_t args[1] = {[STDOUT_ARG_SERIAL] = {.iface = test_if_handle(&stdout_test_refused.header, PP_SERIAL)}};

    stdout_test_line[0] = '\0';
    ASSERT_EQ(0, stdout_init(NULL, NULL, args, test_alloc(stdout_storage_size)));
    rtos_delay(STDOUT_TEST_WAIT_TICKS);
    ASSERT(strstr(stdout_test_line, "[stdout error]: Cannot configure serial port\n") != NULL);

    log_println("next");
    rtos_delay(STDOUT_TEST_WAIT_TICKS);
    ASSERT(strstr(stdout_test_line, "next\n") != NULL);
    ASSERT_EQ(0, stdout_test_refused_writes);
    PASS();
}

/**
 * A stage with a schedule and a parameter, then a log output on a port that refuses, then a node on the schedule, each
 * as its `mod` line initializes it: the node starts and runs
 *
 * @verifies nffwcom-log-2@1
 */
TEST stdout_test_refused_stage(
    void)
{
    static const char cfg[] = "begin main 0.1\nsch s 0\nmod - sch_manual s 100\nvar v bool false\nend main\n";
    char reason[IDENTITY_REASON_SIZE];
    md_arg_t args[2] = {[STDOUT_ARG_SERIAL] = {.iface = test_if_handle(&stdout_test_refused.header, PP_SERIAL)}};
    const md_decl_t *decl = NULL;
    const bool *out;
    lk_type_t type;
    int i;

    for (i = 0; i < md_get_decl_count(); i++) {
        if (strcmp(md_get_decl_by_id(i)->name, "not_b") == 0) {
            decl = md_get_decl_by_id(i);
        }
    }
    ASSERT(decl != NULL);
    ASSERT_EQ(0, test_disk_load(cfg, sizeof(cfg) - 1));
    ASSERT_EQ(0, stdout_init(NULL, NULL, args, test_alloc(stdout_storage_size)));

    args[LOGIC_NOT_B_ARG_SCHEDULE].sched = sc_get("s");
    args[LOGIC_NOT_B_ARG_IN].name = "@v";
    ASSERT_EQ(0, decl->init(decl, "n", args, test_alloc(*decl->storage_size)));
    ASSERT_EQ(0, lk_connect(reason));
    ASSERT_EQ(0, sc_start(reason));
    out = lk_find("n.out", &type);
    ASSERT(out != NULL && type == LK_TYPE_BOOL);
    ASSERT_FALSE(*out);
    sc_trigger(sc_get("s"));
    for (i = 0; i < STDOUT_TEST_LIMIT_TICKS && !*(volatile const bool *) out; i++) {
        rtos_delay(1);
    }
    ASSERT(*out);
    PASS();
}

/* A call of the log between two reads of the tick, which can be several ticks apart on a busy computer */
typedef struct {
    rtos_tick_t before;
    rtos_tick_t after;
} stdout_test_call_t;

static stdout_test_call_t stdout_test_second;
static volatile bool stdout_test_second_done;

static void stdout_test_second_writer(
    void *storage)
{
    rtos_delay(STDOUT_TEST_WAIT_TICKS);
    stdout_test_second.before = rtos_tick_count();
    log_println("two");
    stdout_test_second.after = rtos_tick_count();
    stdout_test_second_done = true;
    for (;;) {
        rtos_delay(RTOS_WAIT_FOREVER);
    }
}

/**
 * Checks a line against its text, its task and its call
 */
static enum greatest_test_res stdout_test_expect(
    const char *line,
    const stdout_test_call_t *call,
    const char *task,
    const char *text)
{
    unsigned int minutes;
    unsigned int seconds;
    unsigned int ms;
    unsigned int hours;
    char expected[sizeof(stdout_test_lines[0])];
    rtos_tick_t time;

    ASSERT_EQ(4, sscanf(line, "%u:%2u:%2u.%3u", &hours, &minutes, &seconds, &ms));
    time = ((hours * 60 + minutes) * 60 + seconds) * 1000 + ms;
    ASSERT_GTE(time, call->before);
    ASSERT_LTE(time, call->after);
    snprintf(expected, sizeof(expected), "  %-16s: %s\n", task, text);
    ASSERT_STR_EQ(expected, &line[strlen("  0:00:00.000")]);
    PASS();
}

/**
 * Lines that wait for the port have the time and the task of their origin
 *
 * @verifies nffwcom-log-1@1
 */
TEST stdout_test_origin(
    void)
{
    static if_serial_t slow = {.configure = stdout_test_configure, .tx_write = stdout_test_slow_write};
    static RTOS_TASK_STACK_MODULE(NFCP) stack;
    md_arg_t args[1] = {[STDOUT_ARG_SERIAL] = {.iface = test_if_handle(&slow.header, PP_SERIAL)}};
    rtos_task_t *writer;
    stdout_test_call_t first;
    int i;

    stdout_test_hold = true;
    ASSERT_EQ(0, stdout_init(NULL, NULL, args, test_alloc(stdout_storage_size)));
    log_println("zero");
    for (i = 0; i < STDOUT_TEST_LIMIT_TICKS && !stdout_test_held; i++) {
        rtos_delay(1);
    }
    ASSERT(stdout_test_held);
    first.before = rtos_tick_count();
    log_println("one");
    first.after = rtos_tick_count();
    ASSERT_EQ(0, RTOS_TASK_MODULE(NFCP, "second", &writer, &stack, stdout_test_second_writer, NULL));
    for (i = 0; i < STDOUT_TEST_LIMIT_TICKS && !stdout_test_second_done; i++) {
        rtos_delay(1);
    }
    ASSERT(stdout_test_second_done);
    ASSERT_GT(stdout_test_second.before, first.after);
    ASSERT_EQ(0, stdout_test_lines_count);
    /* The time of the output differs from both */
    rtos_delay(STDOUT_TEST_WAIT_TICKS);
    stdout_test_hold = false;
    for (i = 0; i < STDOUT_TEST_LIMIT_TICKS && stdout_test_lines_count < 3; i++) {
        rtos_delay(1);
    }

    ASSERT_EQ(3, stdout_test_lines_count);
    CHECK_CALL(stdout_test_expect(stdout_test_lines[1], &first, rtos_task_name(rtos_task_current()), "one"));
    CHECK_CALL(stdout_test_expect(stdout_test_lines[2], &stdout_test_second, rtos_task_name(writer), "two"));
    PASS();
}

SUITE(stdout_suite)
{
    /* First, as cf_error() reads the location that a load leaves */
    RUN_TEST(stdout_test_refused_stage);
    RUN_TEST(stdout_test_configure_refused);
    RUN_TEST(stdout_test_longest_line);
    RUN_TEST(stdout_test_origin);
}

GREATEST_MAIN_DEFS();

static void stdout_test_task(
    void *storage)
{
    md_arg_t args[1] = {[STDOUT_ARG_SERIAL] = {.iface = test_if_handle(&stdout_test_serial.header, PP_SERIAL)}};

    if (!test_disk_start() || stdout_init(NULL, NULL, args, test_alloc(stdout_storage_size)) != 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(stdout_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, stdout_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
