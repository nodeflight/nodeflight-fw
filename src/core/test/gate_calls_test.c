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
 * Runs the calls of the gates in a task of the second of three stages, each in a child process: one with the objects and
 * the memory of the stage returns, and one with those of another stage, of the kernel or of no one halts. The host has
 * no protection, so a call is direct, and kernel_object_get() and task_memory.h check what a chip
 * checks by its regions, except a write to the memory of the kernel (target/native/task_memory.c).
 */

#include "core/identity.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "core/scheduler.h"
#include "core/test/test_interface.h"
#include "integration/gate.h"
#include "integration/rtos.h"
#include "integration/stage.h"
#include "integration/task_memory.h"
#include "integration/test/test_alloc.h"

#include "greatest.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define GATE_TEST_BYTES 16
/* More than the buffers of the other calls have */
#define GATE_TEST_WIDTHS 100

#define GATE_TEST_CHILD_MS 10000

/* Exit status of a child: the driver got the call as it should, or not */
#define GATE_TEST_DONE   0
#define GATE_TEST_MISSED 1

typedef RTOS_TASK_STACK(SYS_ALLOCATION_SC_STACK_WORDS) gate_test_stack_t;

/* What one stage has. The arguments that a call reads are here too: the stack of a task on the host is not */
typedef struct gate_test_stage_s {
    uint32_t value;
    uint32_t widths[GATE_TEST_WIDTHS];
    if_spi_cf_t spi_config;
    if_spi_transfer_args_t transfer;
    log_line_t line;
    /* Last: with the first stage, the next byte is of the second */
    uint8_t bytes[GATE_TEST_BYTES];
} gate_test_stage_t;

typedef struct gate_test_handles_s {
    if_gpio_handle_t gpio;
    if_serial_handle_t serial;
    if_pwm_handle_t pwm;
    if_spi_handle_t spi;
    sc_handle_t sched;
} gate_test_handles_t;

typedef struct gate_test_drivers_s {
    if_gpio_t gpio;
    if_serial_t serial;
    if_pwm_t pwm;
    if_spi_t spi;
} gate_test_drivers_t;

/* 0 is the stage before, 1 that of the task, 2 the one after */
#define GATE_TEST_BEFORE 0
#define GATE_TEST_OWN    1
#define GATE_TEST_AFTER  2
#define GATE_TEST_STAGES 3
static gate_test_stage_t *gate_test_stages[GATE_TEST_STAGES];
static gate_test_handles_t gate_test_handles[GATE_TEST_STAGES];
static gate_test_drivers_t gate_test_drivers[GATE_TEST_STAGES];

/* Calls that a driver got, in the child */
static int gate_test_calls;

/* The buffer of the PWM driver */
static uint32_t gate_test_pulses[GATE_TEST_WIDTHS];

static void gate_test_gpio_set(
    if_gpio_t *iface,
    bool value)
{
    gate_test_calls++;
}

static bool gate_test_gpio_get(
    if_gpio_t *iface)
{
    gate_test_calls++;
    return true;
}

static int gate_test_serial_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    gate_test_calls++;
    return dst_size;
}

static void gate_test_pwm_set_width(
    if_pwm_t *iface,
    uint32_t width)
{
    gate_test_calls++;
}

static int gate_test_pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    RTOS_ASSERT(count <= GATE_TEST_WIDTHS);
    task_memory_read(gate_test_pulses, widths, count * sizeof(*widths));
    gate_test_calls++;
    return 0;
}

static int gate_test_pwm_receive(
    if_pwm_t *iface,
    uint32_t *widths,
    uint16_t count)
{
    RTOS_ASSERT(count <= GATE_TEST_WIDTHS);
    task_memory_write(widths, gate_test_pulses, count * sizeof(*widths));
    gate_test_calls++;
    return count;
}

/* A driver looks the pin up, as spi_select_configure() */
static int gate_test_spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    if_gpio_get(config->cs);
    gate_test_calls++;
    return 0;
}

static int gate_test_spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    gate_test_calls++;
    return 0;
}

static const gate_test_drivers_t gate_test_driver = {
    .gpio = {.set_value = gate_test_gpio_set, .get_value = gate_test_gpio_get},
    .serial = {.rx_read = gate_test_serial_read},
    .pwm = {.set_width = gate_test_pwm_set_width, .send = gate_test_pwm_send, .receive = gate_test_pwm_receive},
    .spi = {.configure = gate_test_spi_configure, .transfer = gate_test_spi_transfer},
};

typedef enum gate_test_expect_e {
    GATE_TEST_PASSES,
    GATE_TEST_HALTS
} gate_test_expect_t;

typedef void (*gate_test_run_t)(
    const gate_test_handles_t *handles,
    int variant);

typedef struct gate_test_case_s {
    gate_number_t call;
    /* The stage whose handles the call gets */
    int stage;
    /* Of the buffer, by the call */
    int variant;
    gate_test_expect_t expect;
} gate_test_case_t;

/* The buffers. Each has GATE_TEST_BYTES */
enum {
    BUFFER_OWN,
    BUFFER_BEFORE,
    BUFFER_AFTER,
    BUFFER_CONSTANT,
    BUFFER_NONE,
    /* Ends one byte after the last one of the stage before, which is the first one of the stage */
    BUFFER_ACROSS,
    /* Starts in the stage, and its size wraps the address */
    BUFFER_NEGATIVE,
    BUFFER_NONE_NEGATIVE,
    /* The widths of the stage, GATE_TEST_WIDTHS */
    BUFFER_WIDTHS
};

static void *gate_test_buffer(
    int variant)
{
    static const uint32_t constant[GATE_TEST_BYTES / sizeof(uint32_t)] = {0};

    switch (variant) {
    case BUFFER_OWN:
    case BUFFER_NEGATIVE:
        return gate_test_stages[GATE_TEST_OWN]->bytes;
    case BUFFER_BEFORE:
        return gate_test_stages[GATE_TEST_BEFORE]->bytes;
    case BUFFER_AFTER:
        return gate_test_stages[GATE_TEST_AFTER]->bytes;
    case BUFFER_CONSTANT:
        return (void *) constant;
    case BUFFER_ACROSS:
        return (uint8_t *) stage_get_range(rtos_task_stage(rtos_task_current())).start - GATE_TEST_BYTES + 1;
    default:
        return NULL;
    }
}

static int gate_test_size(
    int variant)
{
    return variant == BUFFER_NEGATIVE || variant == BUFFER_NONE_NEGATIVE ? -1 : GATE_TEST_BYTES;
}

static void gate_test_rtos_delay(
    const gate_test_handles_t *handles,
    int variant)
{
    /* No wait: the child has one task only */
    rtos_delay(0);
    gate_test_calls++;
}

/* The variant is the kind */
static void gate_test_rtos_task_notify_take(
    const gate_test_handles_t *handles,
    int variant)
{
    rtos_task_notify_take((rtos_notify_t) variant, 0, 0);
    gate_test_calls++;
}

static void gate_test_sc_trigger_handle(
    const gate_test_handles_t *handles,
    int variant)
{
    sc_trigger_handle(handles->sched);
    gate_test_calls++;
}

/* The task of the test is not that of a schedule, so the one of its own stage halts too. gate_test_run() has the task */
static void gate_test_sc_wait_run(
    const gate_test_handles_t *handles,
    int variant)
{
    sc_wait_run(handles->sched);
    gate_test_calls++;
}

static void gate_test_sc_next_run(
    const gate_test_handles_t *handles,
    int variant)
{
    sc_next_run(handles->sched);
    gate_test_calls++;
}

static void gate_test_log_send_line(
    const gate_test_handles_t *handles,
    int variant)
{
    log_send_line(variant == BUFFER_OWN ? &gate_test_stages[GATE_TEST_OWN]->line : gate_test_buffer(variant));
    gate_test_calls++;
}

static void gate_test_if_gpio_set_value(
    const gate_test_handles_t *handles,
    int variant)
{
    if_gpio_set_value(handles->gpio, true);
}

static void gate_test_if_gpio_get_value(
    const gate_test_handles_t *handles,
    int variant)
{
    if_gpio_get_value(handles->gpio);
}

static void gate_test_if_serial_rx_read(
    const gate_test_handles_t *handles,
    int variant)
{
    if_serial_rx_read(handles->serial, gate_test_buffer(variant), gate_test_size(variant), 0);
}

static void gate_test_if_pwm_set_width(
    const gate_test_handles_t *handles,
    int variant)
{
    if_pwm_set_width(handles->pwm, 1);
}

static void gate_test_fill_widths(
    uint32_t *widths)
{
    for (uint32_t i = 0; i < GATE_TEST_WIDTHS; i++) {
        widths[i] = i + 1;
    }
}

static void gate_test_if_pwm_send(
    const gate_test_handles_t *handles,
    int variant)
{
    uint32_t *widths = gate_test_stages[GATE_TEST_OWN]->widths;

    if (variant != BUFFER_WIDTHS) {
        if_pwm_send(handles->pwm, gate_test_buffer(variant), GATE_TEST_BYTES / sizeof(uint32_t));
        return;
    }
    gate_test_fill_widths(widths);
    if_pwm_send(handles->pwm, widths, GATE_TEST_WIDTHS);
    RTOS_ASSERT(memcmp(gate_test_pulses, widths, sizeof(gate_test_pulses)) == 0);
}

static void gate_test_if_pwm_receive(
    const gate_test_handles_t *handles,
    int variant)
{
    uint32_t *widths = gate_test_stages[GATE_TEST_OWN]->widths;

    if (variant != BUFFER_WIDTHS) {
        if_pwm_receive(handles->pwm, gate_test_buffer(variant), GATE_TEST_BYTES / sizeof(uint32_t));
        return;
    }
    gate_test_fill_widths(gate_test_pulses);
    if_pwm_receive(handles->pwm, widths, GATE_TEST_WIDTHS);
    RTOS_ASSERT(memcmp(gate_test_pulses, widths, sizeof(gate_test_pulses)) == 0);
}

/* The variant is the stage of the chip select, or a buffer from 100 on */
static void gate_test_if_spi_configure(
    const gate_test_handles_t *handles,
    int variant)
{
    if_spi_cf_t *config = &gate_test_stages[GATE_TEST_OWN]->spi_config;

    if (variant >= 100) {
        if_spi_configure(handles->spi, gate_test_buffer(variant - 100));
        return;
    }
    config->cs = gate_test_handles[variant].gpio;
    if_spi_configure(handles->spi, config);
}

/* The variant is the buffer to send, 100 and more the one to receive, and 200 and more that of the arguments */
static void gate_test_if_spi_transfer_args(
    const gate_test_handles_t *handles,
    int variant)
{
    if_spi_transfer_args_t *args = &gate_test_stages[GATE_TEST_OWN]->transfer;
    int unused;

    *args = (if_spi_transfer_args_t) {.length = gate_test_size(variant % 100)};
    if (variant >= 200) {
        args = gate_test_buffer(variant - 200);
    } else if (variant >= 100) {
        args->rx_buf = gate_test_buffer(variant - 100);
    } else {
        args->tx_buf = gate_test_buffer(variant);
    }
    unused = if_spi_transfer_args(handles->spi, args);
    (void) unused;
}

typedef struct gate_test_call_s {
    const char *name;
    gate_test_run_t run;
} gate_test_call_t;

static const gate_test_call_t gate_test_call[GATE_COUNT] = {
    [GATE_RTOS_DELAY] = {"rtos_delay", gate_test_rtos_delay},
    [GATE_RTOS_TASK_NOTIFY_TAKE] = {"rtos_task_notify_take", gate_test_rtos_task_notify_take},
    [GATE_SC_TRIGGER_HANDLE] = {"sc_trigger_handle", gate_test_sc_trigger_handle},
    [GATE_SC_WAIT_RUN] = {"sc_wait_run", gate_test_sc_wait_run},
    [GATE_SC_NEXT_RUN] = {"sc_next_run", gate_test_sc_next_run},
    [GATE_LOG_SEND_LINE] = {"log_send_line", gate_test_log_send_line},
    [GATE_IF_GPIO_SET_VALUE] = {"if_gpio_set_value", gate_test_if_gpio_set_value},
    [GATE_IF_GPIO_GET_VALUE] = {"if_gpio_get_value", gate_test_if_gpio_get_value},
    [GATE_IF_SERIAL_RX_READ] = {"if_serial_rx_read", gate_test_if_serial_rx_read},
    [GATE_IF_PWM_SET_WIDTH] = {"if_pwm_set_width", gate_test_if_pwm_set_width},
    [GATE_IF_PWM_SEND] = {"if_pwm_send", gate_test_if_pwm_send},
    [GATE_IF_PWM_RECEIVE] = {"if_pwm_receive", gate_test_if_pwm_receive},
    [GATE_IF_SPI_CONFIGURE] = {"if_spi_configure", gate_test_if_spi_configure},
    [GATE_IF_SPI_TRANSFER_ARGS] = {"if_spi_transfer_args", gate_test_if_spi_transfer_args},
};

/* The handle of the own stage passes, those of the two others do not */
#define GATE_TEST_HANDLE(_call, _variant)                                                                     \
    {_call, GATE_TEST_OWN, _variant, GATE_TEST_PASSES}, {_call, GATE_TEST_BEFORE, _variant, GATE_TEST_HALTS}, \
    {                                                                                                         \
        _call, GATE_TEST_AFTER, _variant, GATE_TEST_HALTS                                                     \
    }

#define GATE_TEST_HANDLE_HALTS(_call)                                                          \
    {_call, GATE_TEST_OWN, 0, GATE_TEST_HALTS}, {_call, GATE_TEST_BEFORE, 0, GATE_TEST_HALTS}, \
    {                                                                                          \
        _call, GATE_TEST_AFTER, 0, GATE_TEST_HALTS                                             \
    }

/* A buffer, or another variant of the call, with the handle of the own stage */
#define GATE_TEST_BUFFER(_call, _variant, _expect) {_call, GATE_TEST_OWN, _variant, _expect}

#define GATE_TEST_BUFFER_READ(_call, _base)                                 \
    GATE_TEST_BUFFER(_call, _base + BUFFER_OWN, GATE_TEST_PASSES),          \
        GATE_TEST_BUFFER(_call, _base + BUFFER_BEFORE, GATE_TEST_PASSES),   \
        GATE_TEST_BUFFER(_call, _base + BUFFER_CONSTANT, GATE_TEST_PASSES), \
        GATE_TEST_BUFFER(_call, _base + BUFFER_AFTER, GATE_TEST_HALTS),     \
        GATE_TEST_BUFFER(_call, _base + BUFFER_ACROSS, GATE_TEST_HALTS)

#define GATE_TEST_BUFFER_WRITE(_call, _base)                             \
    GATE_TEST_BUFFER(_call, _base + BUFFER_OWN, GATE_TEST_PASSES),       \
        GATE_TEST_BUFFER(_call, _base + BUFFER_BEFORE, GATE_TEST_HALTS), \
        GATE_TEST_BUFFER(_call, _base + BUFFER_AFTER, GATE_TEST_HALTS),  \
        GATE_TEST_BUFFER(_call, _base + BUFFER_ACROSS, GATE_TEST_HALTS)

static const gate_test_case_t gate_test_cases[] = {
    {GATE_RTOS_DELAY, GATE_TEST_OWN, 0, GATE_TEST_PASSES},
    GATE_TEST_BUFFER(GATE_RTOS_TASK_NOTIFY_TAKE, RTOS_NOTIFY_EVENT, GATE_TEST_PASSES),
    GATE_TEST_BUFFER(GATE_RTOS_TASK_NOTIFY_TAKE, RTOS_NOTIFY_COUNT, GATE_TEST_HALTS),
    GATE_TEST_HANDLE(GATE_SC_TRIGGER_HANDLE, 0),
    GATE_TEST_HANDLE_HALTS(GATE_SC_WAIT_RUN),
    GATE_TEST_HANDLE_HALTS(GATE_SC_NEXT_RUN),
    GATE_TEST_BUFFER(GATE_LOG_SEND_LINE, BUFFER_OWN, GATE_TEST_PASSES),
    GATE_TEST_BUFFER(GATE_LOG_SEND_LINE, BUFFER_AFTER, GATE_TEST_HALTS),
    GATE_TEST_BUFFER(GATE_LOG_SEND_LINE, BUFFER_ACROSS, GATE_TEST_HALTS),
    GATE_TEST_HANDLE(GATE_IF_GPIO_SET_VALUE, 0),
    GATE_TEST_HANDLE(GATE_IF_GPIO_GET_VALUE, 0),
    GATE_TEST_HANDLE(GATE_IF_SERIAL_RX_READ, BUFFER_OWN),
    GATE_TEST_BUFFER_WRITE(GATE_IF_SERIAL_RX_READ, 0),
    GATE_TEST_BUFFER(GATE_IF_SERIAL_RX_READ, BUFFER_NEGATIVE, GATE_TEST_HALTS),
    GATE_TEST_HANDLE(GATE_IF_PWM_SET_WIDTH, 0),
    GATE_TEST_HANDLE(GATE_IF_PWM_SEND, BUFFER_OWN),
    GATE_TEST_BUFFER_READ(GATE_IF_PWM_SEND, 0),
    GATE_TEST_BUFFER(GATE_IF_PWM_SEND, BUFFER_WIDTHS, GATE_TEST_PASSES),
    GATE_TEST_HANDLE(GATE_IF_PWM_RECEIVE, BUFFER_OWN),
    GATE_TEST_BUFFER_WRITE(GATE_IF_PWM_RECEIVE, 0),
    GATE_TEST_BUFFER(GATE_IF_PWM_RECEIVE, BUFFER_WIDTHS, GATE_TEST_PASSES),
    GATE_TEST_HANDLE(GATE_IF_SPI_CONFIGURE, GATE_TEST_OWN),
    GATE_TEST_BUFFER(GATE_IF_SPI_CONFIGURE, GATE_TEST_BEFORE, GATE_TEST_HALTS),
    GATE_TEST_BUFFER(GATE_IF_SPI_CONFIGURE, GATE_TEST_AFTER, GATE_TEST_HALTS),
    GATE_TEST_BUFFER(GATE_IF_SPI_CONFIGURE, 100 + BUFFER_AFTER, GATE_TEST_HALTS),
    GATE_TEST_HANDLE(GATE_IF_SPI_TRANSFER_ARGS, BUFFER_OWN),
    GATE_TEST_BUFFER_READ(GATE_IF_SPI_TRANSFER_ARGS, 0),
    GATE_TEST_BUFFER(GATE_IF_SPI_TRANSFER_ARGS, BUFFER_NONE, GATE_TEST_PASSES),
    GATE_TEST_BUFFER(GATE_IF_SPI_TRANSFER_ARGS, BUFFER_NEGATIVE, GATE_TEST_HALTS),
    GATE_TEST_BUFFER(GATE_IF_SPI_TRANSFER_ARGS, BUFFER_NONE_NEGATIVE, GATE_TEST_HALTS),
    GATE_TEST_BUFFER_WRITE(GATE_IF_SPI_TRANSFER_ARGS, 100),
    GATE_TEST_BUFFER(GATE_IF_SPI_TRANSFER_ARGS, 200 + BUFFER_AFTER, GATE_TEST_HALTS),
};
#define GATE_TEST_CASES_COUNT (sizeof(gate_test_cases) / sizeof(gate_test_cases[0]))

/* The wait status of the child of each case */
static int gate_test_status[GATE_TEST_CASES_COUNT];
static volatile bool gate_test_finished;

static int gate_test_run_child(
    const gate_test_case_t *test)
{
    const struct rlimit no_core = {0};
    int status = -1;
    pid_t pid = fork();

    if (pid == 0) {
        setrlimit(RLIMIT_CORE, &no_core);
        close(STDERR_FILENO);
        gate_test_call[test->call].run(&gate_test_handles[test->stage], test->variant);
        _exit(gate_test_calls == 1 ? GATE_TEST_DONE : GATE_TEST_MISSED);
    }
    if (pid < 0) {
        return status;
    }
    /* A wait that a check should have stopped has no end */
    for (int left = GATE_TEST_CHILD_MS; waitpid(pid, &status, WNOHANG) == 0; left--) {
        if (left == 0) {
            kill(pid, SIGKILL);
        }
        rtos_delay(rtos_ms_to_ticks(1));
    }
    return status;
}

static void gate_test_stage_task(
    void *storage)
{
    for (size_t i = 0; i < GATE_TEST_CASES_COUNT; i++) {
        gate_test_status[i] = gate_test_run_child(&gate_test_cases[i]);
    }
    /* Not in a child: the line goes through the log */
    log_send_line(&gate_test_stages[GATE_TEST_OWN]->line);
    gate_test_finished = true;
    rtos_task_suspend_self();
}

TEST gate_test_checks(
    void)
{
    static char message[160];

    for (size_t i = 0; i < GATE_TEST_CASES_COUNT; i++) {
        const gate_test_case_t *test = &gate_test_cases[i];
        int status = gate_test_status[i];
        bool as_expected = test->expect == GATE_TEST_PASSES ? WIFEXITED(status) && WEXITSTATUS(status) == GATE_TEST_DONE
                                                            : WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;

        snprintf(
            message,
            sizeof(message),
            "%s, stage %d, variant %d: wait status 0x%x",
            gate_test_call[test->call].name,
            test->stage,
            test->variant,
            status);
        ASSERTm(message, as_expected);
    }
    PASS();
}

/* A new call needs a function in the table, and a case */
TEST gate_test_complete(
    void)
{
    for (int call = 0; call < GATE_COUNT; call++) {
        bool found = false;

        for (size_t i = 0; i < GATE_TEST_CASES_COUNT; i++) {
            found |= gate_test_cases[i].call == call;
        }
        ASSERT(found);
        ASSERT(gate_functions[call] != NULL);
    }
    PASS();
}

static rtos_task_t *gate_test_task;
static rtos_task_t *gate_test_line_task;
static size_t gate_test_line_len;

static void gate_test_log(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    gate_test_line_task = task;
    gate_test_line_len = strlen(message);
}

/* The line of the stage has a wrong pointer to its task, and no end */
TEST gate_test_log_line(
    void)
{
    rtos_delay(rtos_ms_to_ticks(20));
    ASSERT_EQ(gate_test_task, gate_test_line_task);
    ASSERT_EQ(LOG_MAX_LEN, gate_test_line_len);
    PASS();
}

/* Ends the first run itself, by the gate, and is back at the second trigger */
static void gate_test_client_init(
    float period_sec,
    void *storage)
{
}

static int gate_test_client_runs;
static int gate_test_client_returns;

static void gate_test_client_run(
    void *storage)
{
    gate_test_client_runs++;
    if (gate_test_client_runs == 1) {
        sc_next_run(gate_test_handles[GATE_TEST_OWN].sched);
        gate_test_client_returns++;
    }
}

TEST gate_test_run(
    void)
{
    char reason[IDENTITY_REASON_SIZE];
    sc_t *sched = sc_get("own");
    sc_timing_t timing;

    ASSERT_EQ(0, sc_start(reason));
    sc_trigger(sched);
    rtos_delay(rtos_ms_to_ticks(20));
    sc_get_timing(sched, &timing);
    ASSERT_EQ(1, timing.runs);
    ASSERT_EQ(1, gate_test_client_runs);
    ASSERT_EQ(0, gate_test_client_returns);
    sc_trigger(sched);
    rtos_delay(rtos_ms_to_ticks(20));
    sc_get_timing(sched, &timing);
    ASSERT_EQ(2, timing.runs);
    ASSERT_EQ(1, gate_test_client_runs);
    ASSERT_EQ(1, gate_test_client_returns);
    PASS();
}

SUITE(gate_suite)
{
    RUN_TEST(gate_test_complete);
    RUN_TEST(gate_test_checks);
    RUN_TEST(gate_test_log_line);
    RUN_TEST(gate_test_run);
}

GREATEST_MAIN_DEFS();

static void gate_test_create_stage(
    int number)
{
    static const char *const names[GATE_TEST_STAGES] = {"before", "own", "after"};
    gate_test_drivers_t *drivers = &gate_test_drivers[number];
    gate_test_handles_t *handles = &gate_test_handles[number];
    gate_test_stage_t *stage;
    sc_t *sched;

    RTOS_ASSERT(stage_begin() == 0);
    stage = test_alloc(sizeof(*stage));
    gate_test_stages[number] = stage;
    memset(stage->line.buffer, 'x', sizeof(stage->line.buffer));
    stage->line.task = (rtos_task_t *) stage;

    *drivers = gate_test_driver;
    handles->gpio = IF_GPIO(test_if_handle(&drivers->gpio.header, PP_GPIO));
    handles->serial = IF_SERIAL(test_if_handle(&drivers->serial.header, PP_SERIAL));
    handles->pwm = IF_PWM(test_if_handle(&drivers->pwm.header, PP_PWM));
    handles->spi = IF_SPI(test_if_handle(&drivers->spi.header, PP_SPI));
    sched = sc_define(names[number], 0);
    RTOS_ASSERT(sc_configure_source(sched, 0.001f) == 0);
    handles->sched = sc_get_handle(sched);
    if (number == GATE_TEST_OWN) {
        RTOS_ASSERT(sc_register_client(sched, gate_test_client_init, gate_test_client_run, NULL) == 0);
    }
}

static void gate_test_main_task(
    void *storage)
{
    static log_output_t output;
    gate_test_stack_t *stack = NULL;

    log_init();
    log_register(&output, gate_test_log, NULL);
    for (int i = 0; i < GATE_TEST_STAGES; i++) {
        gate_test_create_stage(i);
        if (i == GATE_TEST_OWN) {
            stack = test_alloc(sizeof(*stack));
        }
    }
    RTOS_ASSERT(RTOS_TASK_SCHEDULE("test", 0, &gate_test_task, stack, gate_test_stage_task, NULL) == 0);
    while (!gate_test_finished) {
        rtos_delay(1);
    }
    RUN_SUITE(gate_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, gate_test_main_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
