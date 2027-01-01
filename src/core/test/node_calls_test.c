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
 * Calls each function of the core that a node calls in a run, while nobody can give what it may need: the tasks of the
 * log and of the fault monitoring are held, the queue of the log is full, and the scheduler is suspended, so that no
 * other task runs before the call returns. FreeRTOS stops the program at a wait with the scheduler suspended, also at
 * one that would not have to wait now.
 *
 * The list is what the runs in src/fundamentals, src/common and src/management call, and sc_trigger_handle(), for a
 * node that triggers a schedule. The functions of a driver are behind those of core/interface_types.h, and have a
 * requirement of their own.
 */

#include "core/capture.h"
#include "core/fault_monitor.h"
#include "core/identity.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "core/model_time.h"
#include "core/scheduler.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"

#include "FreeRTOS.h"
#include "task.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

/* More than the queue of the log holds */
#define NODE_CALLS_TEST_LINES (LOG_QUEUE_LEN + 4)
#define NODE_CALLS_TEST_RING  64

typedef struct node_calls_test_call_s {
    const char *name;
    void (*call)(void);
} node_calls_test_call_t;

static sc_t *node_calls_test_sched;
static sc_t *node_calls_test_other;
static fault_monitor_t *node_calls_test_fault;
static if_gpio_handle_t node_calls_test_gpio;
static if_pwm_handle_t node_calls_test_pwm;
static capture_buffer_t node_calls_test_buffer;
static capture_run_t node_calls_test_capture;

static volatile bool node_calls_test_log_held;
static volatile bool node_calls_test_fault_held;

/* The call of the next run, and the one that has returned */
static const node_calls_test_call_t *volatile node_calls_test_next;
static const node_calls_test_call_t *volatile node_calls_test_done;
static int node_calls_test_driver_calls;

static void node_calls_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    node_calls_test_log_held = true;
    rtos_task_suspend_self();
}

static bool node_calls_test_writer(
    const char *line,
    void *storage)
{
    node_calls_test_fault_held = true;
    rtos_task_suspend_self();
    return true;
}

static void node_calls_test_gpio_set(
    if_gpio_t *iface,
    bool value)
{
    node_calls_test_driver_calls++;
}

static bool node_calls_test_gpio_get(
    if_gpio_t *iface)
{
    node_calls_test_driver_calls++;
    return false;
}

static void node_calls_test_pwm_width(
    if_pwm_t *iface,
    uint32_t width)
{
    node_calls_test_driver_calls++;
}

static int node_calls_test_pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    node_calls_test_driver_calls++;
    return -1;
}

static int node_calls_test_pwm_receive(
    if_pwm_t *iface,
    uint32_t *widths,
    uint16_t count)
{
    node_calls_test_driver_calls++;
    return -1;
}

static void node_calls_test_log(
    void)
{
    log_println("%d", 1);
}

static void node_calls_test_model_time(
    void)
{
    model_time_now();
}

static void node_calls_test_report(
    void)
{
    fault_monitor_report(node_calls_test_fault);
}

static void node_calls_test_trigger(
    void)
{
    sc_trigger_handle(sc_get_handle(node_calls_test_other));
}

static void node_calls_test_load_state(
    void)
{
    identity_get_load_state();
}

/* As the recorder, which starts and stops in a run */
static void node_calls_test_capture_start(
    void)
{
    const capture_config_t config = {
        .sched = node_calls_test_other,
        .decimation = 1,
        .channel_count = 1,
        .batch = 1,
        .reader = rtos_task_current(),
    };

    capture_start(&node_calls_test_capture, &node_calls_test_buffer, &config);
}

static void node_calls_test_capture_stop(
    void)
{
    capture_stop(&node_calls_test_capture);
}

static void node_calls_test_set_value(
    void)
{
    if_gpio_set_value(node_calls_test_gpio, true);
}

static void node_calls_test_get_value(
    void)
{
    if_gpio_get_value(node_calls_test_gpio);
}

static void node_calls_test_set_width(
    void)
{
    if_pwm_set_width(node_calls_test_pwm, 1);
}

static void node_calls_test_send(
    void)
{
    const uint32_t widths[1] = {0};

    if_pwm_send(node_calls_test_pwm, widths, 1);
}

static void node_calls_test_receive(
    void)
{
    uint32_t widths[1];

    if_pwm_receive(node_calls_test_pwm, widths, 1);
}

static const node_calls_test_call_t node_calls_test_calls[] = {
    {"log_println", node_calls_test_log},
    {"model_time_now", node_calls_test_model_time},
    {"fault_monitor_report", node_calls_test_report},
    {"sc_trigger_handle", node_calls_test_trigger},
    {"identity_get_load_state", node_calls_test_load_state},
    {"capture_start", node_calls_test_capture_start},
    {"capture_stop", node_calls_test_capture_stop},
    {"if_gpio_set_value", node_calls_test_set_value},
    {"if_gpio_get_value", node_calls_test_get_value},
    {"if_pwm_set_width", node_calls_test_set_width},
    {"if_pwm_send", node_calls_test_send},
    {"if_pwm_receive", node_calls_test_receive},
};

static void node_calls_test_client_init(
    float period_sec,
    void *storage)
{
}

static void node_calls_test_client_run(
    void *storage)
{
    const node_calls_test_call_t *call = node_calls_test_next;

    if (call == NULL) {
        return;
    }
    vTaskSuspendAll();
    call->call();
    xTaskResumeAll();
    node_calls_test_done = call;
}

static void node_calls_test_idle_run(
    void *storage)
{
}

static bool node_calls_test_wait(
    const volatile bool *held)
{
    int i;

    for (i = 0; i < 3000 && !*held; i++) {
        rtos_delay(rtos_ms_to_ticks(1));
    }
    return *held;
}

/*
 * The log is full, and its task and that of the fault monitoring are held
 *
 * @verifies nffwplt-sch-7@1
 * @verifies nffw-exec-10@1
 * @verifies nffw-mon-6@1
 */
TEST node_calls_test_held(
    void)
{
    size_t i;

    /* The writer first: the log would hold the task of the fault monitoring no longer than a full queue, not at all */
    ASSERT(node_calls_test_wait(&node_calls_test_fault_held));
    for (i = 0; i < NODE_CALLS_TEST_LINES; i++) {
        log_println("%d", (int) i);
    }
    ASSERT(node_calls_test_wait(&node_calls_test_log_held));
    for (i = 0; i < NODE_CALLS_TEST_LINES; i++) {
        log_println("%d", (int) i);
    }

    for (i = 0; i < sizeof(node_calls_test_calls) / sizeof(node_calls_test_calls[0]); i++) {
        /* A trigger returns after the run: the schedule is above this task */
        node_calls_test_next = &node_calls_test_calls[i];
        sc_trigger(node_calls_test_sched);
        ASSERT_EQm(node_calls_test_calls[i].name, &node_calls_test_calls[i], node_calls_test_done);
    }
    ASSERT_EQ(5, node_calls_test_driver_calls);
    PASS();
}

GREATEST_MAIN_DEFS();

static void node_calls_test_task(
    void *storage)
{
    static log_output_t output;
    static if_gpio_t gpio = {
        .set_value = node_calls_test_gpio_set,
        .get_value = node_calls_test_gpio_get,
    };
    static if_pwm_t pwm = {
        .set_width = node_calls_test_pwm_width,
        .send = node_calls_test_pwm_send,
        .receive = node_calls_test_pwm_receive,
    };
    static float value;
    char reason[IDENTITY_REASON_SIZE];

    log_init();
    fault_monitor_init();
    log_register(&output, node_calls_test_log_handler, NULL);
    node_calls_test_fault = fault_monitor_register("test.fault", "node");
    RTOS_ASSERT(node_calls_test_fault != NULL);
    RTOS_ASSERT(fault_monitor_set_writer(node_calls_test_writer, NULL));
    node_calls_test_gpio = IF_GPIO(test_if_handle(&gpio.header, PP_GPIO));
    node_calls_test_pwm = IF_PWM(test_if_handle(&pwm.header, PP_PWM));
    RTOS_ASSERT(capture_buffer_init(&node_calls_test_buffer, 1, NODE_CALLS_TEST_RING) == 0);
    capture_set_channel(&node_calls_test_buffer, 0, LK_TYPE_FLOAT, &value);

    node_calls_test_sched = sc_define("node", 3);
    node_calls_test_other = sc_define("other", 0);
    RTOS_ASSERT(sc_configure_source(node_calls_test_sched, 0.001f) == 0);
    RTOS_ASSERT(sc_configure_source(node_calls_test_other, 0.001f) == 0);
    RTOS_ASSERT(
        sc_register_client(node_calls_test_sched, node_calls_test_client_init, node_calls_test_client_run, NULL) == 0);
    RTOS_ASSERT(
        sc_register_client(node_calls_test_other, node_calls_test_client_init, node_calls_test_idle_run, NULL) == 0);
    RTOS_ASSERT(sc_start(reason) == 0);

    RUN_TEST(node_calls_test_held);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, node_calls_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
