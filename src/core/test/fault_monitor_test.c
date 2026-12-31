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
 * Checks the lines of the faults in the log and to the writer, over their time. The ticks jump; the task of the fault
 * monitoring and the log run as on a device.
 *
 * @program-verifies nffwplt-rep-1@1
 * @program-verifies nffwplt-rep-2@1
 * @program-verifies nffwplt-rep-3@1
 */

#include "core/fault_monitor.h"
#include "core/log.h"
#include "integration/rtos.h"

#include "FreeRTOS.h"
#include "task.h"

#include "greatest.h"

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#define FAULT_MONITOR_TEST_LINES 16
#define FAULT_MONITOR_TEST_LOOPS 2000000

typedef struct fault_monitor_test_output_s {
    char lines[FAULT_MONITOR_TEST_LINES][LOG_MAX_LEN + 1];
    volatile int count;
} fault_monitor_test_output_t;

static fault_monitor_test_output_t fault_monitor_test_log;
static fault_monitor_test_output_t fault_monitor_test_storage;
static volatile bool fault_monitor_test_refuse;
static volatile int fault_monitor_test_refused;

static fault_monitor_t *fault_monitor_test_spi;
static fault_monitor_t *fault_monitor_test_rx;
static volatile uint32_t fault_monitor_test_signals;

static void fault_monitor_test_add(
    fault_monitor_test_output_t *output,
    const char *line)
{
    if (output->count < FAULT_MONITOR_TEST_LINES) {
        strcpy(output->lines[output->count], line);
    }
    output->count++;
}

static void fault_monitor_test_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    fault_monitor_test_add(&fault_monitor_test_log, message);
}

static bool fault_monitor_test_write(
    const char *line,
    void *storage)
{
    if (fault_monitor_test_refuse) {
        fault_monitor_test_refused++;
        return false;
    }
    fault_monitor_test_add(storage, line);
    return true;
}

/** Lets time pass, and then the task look at the faults and the log write its lines */
static void fault_monitor_test_advance(
    uint32_t ms)
{
    xTaskCatchUpTicks(rtos_ms_to_ticks(ms));
    rtos_delay(rtos_ms_to_ticks(250));
}

/** Starts a test with empty outputs, and with every fault free to have a line */
static void fault_monitor_test_clear(
    void)
{
    fault_monitor_test_advance(10000);
    fault_monitor_test_advance(10000);
    fault_monitor_test_log.count = 0;
    fault_monitor_test_storage.count = 0;
    fault_monitor_test_refused = 0;
}

/* A line at once, then one for each 10 s with the number since the last one */
TEST fault_monitor_test_lines(
    void)
{
    int i;

    fault_monitor_test_clear();
    ASSERT_EQ(0, fault_monitor_test_log.count);

    fault_monitor_report(fault_monitor_test_spi);
    fault_monitor_test_advance(0);
    ASSERT_EQ(1, fault_monitor_test_log.count);
    ASSERT_STR_EQ("[fault]: test.spi imu x1", fault_monitor_test_log.lines[0]);

    for (i = 0; i < 9; i++) {
        fault_monitor_report(fault_monitor_test_spi);
        fault_monitor_report(fault_monitor_test_spi);
        fault_monitor_test_advance(700);
    }
    ASSERT_EQ(1, fault_monitor_test_log.count);
    /* Another fault does not wait for this one */
    fault_monitor_report(fault_monitor_test_rx);
    fault_monitor_test_advance(0);
    ASSERT_EQ(2, fault_monitor_test_log.count);
    ASSERT_STR_EQ("[fault]: test.rx uart1 x1", fault_monitor_test_log.lines[1]);
    fault_monitor_test_advance(1500);
    ASSERT_EQ(3, fault_monitor_test_log.count);
    ASSERT_STR_EQ("[fault]: test.spi imu x18", fault_monitor_test_log.lines[2]);

    fault_monitor_test_advance(20000);
    ASSERT_EQ(3, fault_monitor_test_log.count);
    PASS();
}

TEST fault_monitor_test_wrap(
    void)
{
    rtos_atomic_u32_t *count = (rtos_atomic_u32_t *) fault_monitor_test_spi;

    fault_monitor_test_clear();
    rtos_atomic_u32_add(count, UINT32_MAX - rtos_atomic_u32_load(count));
    fault_monitor_test_clear();
    fault_monitor_report(fault_monitor_test_spi);
    fault_monitor_report(fault_monitor_test_spi);
    fault_monitor_report(fault_monitor_test_spi);
    ASSERT_EQ(2, rtos_atomic_u32_load(count));
    fault_monitor_test_advance(0);
    ASSERT_EQ(1, fault_monitor_test_log.count);
    ASSERT_STR_EQ("[fault]: test.spi imu x3", fault_monitor_test_log.lines[0]);
    PASS();
}

/* The writer gets the start and the faults from before it, and later what it refused */
TEST fault_monitor_test_writer(
    void)
{
    fault_monitor_test_clear();
    fault_monitor_report(fault_monitor_test_rx);
    fault_monitor_test_advance(0);
    fault_monitor_test_refuse = true;
    ASSERT(fault_monitor_set_writer(fault_monitor_test_write, &fault_monitor_test_storage));
    ASSERT_FALSE(fault_monitor_set_writer(fault_monitor_test_write, NULL));

    /* One try in 10 s, also with new faults */
    fault_monitor_test_advance(0);
    fault_monitor_report(fault_monitor_test_rx);
    fault_monitor_report(fault_monitor_test_spi);
    fault_monitor_test_advance(5000);
    ASSERT_EQ(1, fault_monitor_test_refused);
    ASSERT_EQ(0, fault_monitor_test_storage.count);

    fault_monitor_test_refuse = false;
    fault_monitor_test_advance(5000);
    ASSERT(fault_monitor_test_storage.count >= 3);
    ASSERT_STR_EQ("start", fault_monitor_test_storage.lines[0]);
    ASSERT(strncmp("test.spi imu x", fault_monitor_test_storage.lines[1], 14) == 0);
    ASSERT(strncmp("test.rx uart1 x", fault_monitor_test_storage.lines[2], 15) == 0);
    ASSERT_EQ(3, fault_monitor_test_storage.count);

    /* Refused in between: the log goes on, and nothing is lost for the writer */
    fault_monitor_test_clear();
    fault_monitor_test_refuse = true;
    fault_monitor_report(fault_monitor_test_rx);
    fault_monitor_test_advance(0);
    ASSERT_EQ(1, fault_monitor_test_log.count);
    ASSERT_EQ(1, fault_monitor_test_refused);
    fault_monitor_report(fault_monitor_test_rx);
    fault_monitor_test_refuse = false;
    fault_monitor_test_advance(10000);
    ASSERT_EQ(1, fault_monitor_test_storage.count);
    ASSERT_STR_EQ("test.rx uart1 x2", fault_monitor_test_storage.lines[0]);
    PASS();
}

static void fault_monitor_test_signal(
    int number)
{
    fault_monitor_report(fault_monitor_test_rx);
    fault_monitor_test_signals++;
}

/* A signal interrupts the reports of the task, as an interrupt does on a device */
TEST fault_monitor_test_interrupt(
    void)
{
    const struct itimerval on = {.it_interval = {.tv_usec = 50}, .it_value = {.tv_usec = 50}};
    const struct itimerval off = {0};
    const struct sigaction action = {.sa_handler = fault_monitor_test_signal, .sa_flags = SA_RESTART};
    const rtos_atomic_u32_t *count = (const rtos_atomic_u32_t *) fault_monitor_test_rx;
    uint32_t before = rtos_atomic_u32_load(count);
    int i;

    ASSERT_EQ(0, sigaction(SIGPROF, &action, NULL));
    ASSERT_EQ(0, setitimer(ITIMER_PROF, &on, NULL));
    for (i = 0; i < FAULT_MONITOR_TEST_LOOPS || fault_monitor_test_signals < 10; i++) {
        fault_monitor_report(fault_monitor_test_rx);
    }
    ASSERT_EQ(0, setitimer(ITIMER_PROF, &off, NULL));
    /* One can be on its way */
    rtos_delay(rtos_ms_to_ticks(20));
    ASSERT_EQ_FMT((uint32_t) i + fault_monitor_test_signals, rtos_atomic_u32_load(count) - before, "%u");
    PASS();
}

SUITE(fault_monitor_suite)
{
    RUN_TEST(fault_monitor_test_lines);
    RUN_TEST(fault_monitor_test_wrap);
    RUN_TEST(fault_monitor_test_writer);
    RUN_TEST(fault_monitor_test_interrupt);
}

GREATEST_MAIN_DEFS();

static void fault_monitor_test_task(
    void *storage)
{
    static log_output_t output;

    log_init();
    log_register(&output, fault_monitor_test_handler, NULL);
    fault_monitor_init();
    fault_monitor_test_spi = fault_monitor_register("test.spi", "imu");
    fault_monitor_test_rx = fault_monitor_register("test.rx", "uart1");
    if (fault_monitor_test_spi == NULL || fault_monitor_test_rx == NULL) {
        exit(EXIT_FAILURE);
    }

    RUN_SUITE(fault_monitor_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, fault_monitor_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
