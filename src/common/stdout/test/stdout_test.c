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

#include "core/interface_types.h"
#include "core/log.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "common/stdout/stdout_md.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Time for the log task to write the lines that wait */
#define STDOUT_TEST_WAIT_TICKS 20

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

/* A port that refuses its configure, and counts what it gets to send */
static int stdout_test_refused_writes;

static int stdout_test_refuse(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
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

/* The load goes on, the error is on the other port, and the refused one gets no line */
TEST stdout_test_configure_refused(
    void)
{
    md_arg_t args[1] = {[STDOUT_ARG_SERIAL] = {.iface = test_if_handle(&stdout_test_refused.header, PP_SERIAL)}};

    ASSERT_EQ(0, stdout_init(NULL, NULL, args, test_alloc(stdout_storage_size)));
    rtos_delay(STDOUT_TEST_WAIT_TICKS);
    ASSERT(strstr(stdout_test_line, "[stdout error]: Cannot configure serial port\n") != NULL);

    log_println("next");
    rtos_delay(STDOUT_TEST_WAIT_TICKS);
    ASSERT(strstr(stdout_test_line, "next\n") != NULL);
    ASSERT_EQ(0, stdout_test_refused_writes);
    PASS();
}

SUITE(stdout_suite)
{
    RUN_TEST(stdout_test_configure_refused);
    RUN_TEST(stdout_test_longest_line);
}

GREATEST_MAIN_DEFS();

static void stdout_test_task(
    void *storage)
{
    md_arg_t args[1] = {[STDOUT_ARG_SERIAL] = {.iface = test_if_handle(&stdout_test_serial.header, PP_SERIAL)}};

    log_init();
    if (stdout_init(NULL, NULL, args, test_alloc(stdout_storage_size)) != 0) {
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
    RTOS_TASK_SYSTEM(MAIN, NULL, stdout_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
