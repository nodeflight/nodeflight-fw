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
 * The tasks of the test, and what they do with privilege: the work of their calls, and the helper, a task of the
 * firmware.
 */

#include "gate_test.h"

/* All above main. The attacker preempts the victim, and the helper of the firmware runs only while the victim waits */
#define GATE_TEST_TASK_PRIORITY_FIRMWARE 11
#define GATE_TEST_TASK_PRIORITY_VICTIM   12
#define GATE_TEST_TASK_PRIORITY_ATTACKER 13
#define GATE_TEST_TASK_PRIORITY_HELPER   14

#define GATE_TEST_TASK_TIMEOUT_TICKS 3

#define GATE_TEST_TASK_ROUNDS 1000
#define GATE_TEST_TASK_SERIES 10
#define GATE_TEST_TASK_PENDSV 14

static rtos_task_t *gate_test_task_main_handle;
static rtos_task_t *gate_test_task_victim_handle;
static rtos_task_t *gate_test_task_attacker_handle;
static rtos_task_t *gate_test_task_helper_handle;
static rtos_task_t *gate_test_task_firmware_handle;

static volatile gate_test_job_t gate_test_task_job;
/* How often the victim still gets the job */
static volatile uint32_t gate_test_task_left;

static struct {
    /* The victim is in its body */
    volatile bool waiting;
    volatile bool event;
    volatile uint32_t events;
    volatile uint32_t timeouts;
    /* Runs of each helper with the victim in its body */
    volatile uint32_t runs_stage;
    volatile uint32_t runs_firmware;
    volatile uint32_t wrong;
    volatile uint32_t firmware_control;
} gate_test_task_waits;

static volatile bool gate_test_task_switches_end;
static uint32_t gate_test_task_switches_port;
static uint32_t gate_test_task_switches_rule;

/* The handler of the FreeRTOS port, which gate.c replaces */
void xPortPendSVHandler(void);
void PendSV_Handler(void);

static bool gate_test_task_sleep_until_event(
    rtos_tick_t timeout)
{
    return rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, timeout);
}

static void gate_test_task_wake(
    rtos_task_t *task)
{
    rtos_task_notify(task, RTOS_NOTIFY_EVENT, 1);
}

/** Returns whether the caller runs with privilege, on the stack for tasks */
static bool gate_test_task_has_privilege(
    void)
{
    return (__get_CONTROL() & (CONTROL_nPRIV_Msk | CONTROL_SPSEL_Msk)) == CONTROL_SPSEL_Msk;
}

bool gate_test_task_is_victim(
    void)
{
    return rtos_task_current() == gate_test_task_victim_handle;
}

void gate_test_task_wake_attacker_from_isr(
    void)
{
    rtos_task_notify_from_isr(gate_test_task_attacker_handle, RTOS_NOTIFY_EVENT, 1);
}

uint32_t *gate_test_task_get_victim_frame(
    void)
{
    /* The first field of the control block is the saved stack pointer */
    return *(uint32_t *const volatile *) gate_test_task_victim_handle;
}

const gate_test_gate_t *gate_test_task_get_victim_gate(
    void)
{
    return pvTaskGetThreadLocalStoragePointer(rtos_freertos_task(gate_test_task_victim_handle), 0);
}

static void gate_test_task_create(
    rtos_task_t **handle,
    uint32_t *stack,
    rtos_task_func_t func,
    const char *name,
    uint16_t stack_words,
    unsigned int priority)
{
    /* As the loader creates the task of a module: its stack is in the memory of a stage, so it gets a gate */
    if (rtos_task_create_module(handle, (StackType_t *) stack, func, NULL, name, "gate", stack_words, priority) < 0) {
        RTOS_ASSERT(false);
    }
}

void gate_test_task_init(
    void)
{
    gate_test_stage_t *stage = gate_test_stage;

    gate_test_task_main_handle = rtos_task_current();
    gate_test_task_create(
        &gate_test_task_attacker_handle,
        stage->attacker_stack,
        gate_test_stage_attacker,
        "attacker",
        GATE_TEST_TASK_WORDS,
        GATE_TEST_TASK_PRIORITY_ATTACKER);
    gate_test_task_create(
        &gate_test_task_victim_handle,
        stage->victim_stack,
        gate_test_stage_victim,
        "victim",
        GATE_TEST_VICTIM_WORDS,
        GATE_TEST_TASK_PRIORITY_VICTIM);
}

void gate_test_task_run(
    gate_test_job_t job)
{
    gate_test_board_feed_watchdog();
    gate_test_task_left = job == GATE_TEST_JOB_SWEEP ? gate_test_sweep.steps : 1;
    gate_test_task_job = job;
    gate_test_task_wake(gate_test_task_victim_handle);
    (void) gate_test_task_sleep_until_event(RTOS_WAIT_FOREVER);
}

gate_test_job_t gate_test_task_victim_kernel(
    void)
{
    while (gate_test_task_left == 0) {
        if (gate_test_task_job == GATE_TEST_JOB_CASE) {
            gate_test_fault_end(GATE_TEST_OUTCOME_CONTINUED);
        }
        if (gate_test_task_job != GATE_TEST_JOB_NONE) {
            gate_test_task_job = GATE_TEST_JOB_NONE;
            gate_test_task_wake(gate_test_task_main_handle);
        }
        (void) gate_test_task_sleep_until_event(RTOS_WAIT_FOREVER);
    }
    gate_test_task_left--;

    if (gate_test_task_job == GATE_TEST_JOB_SWEEP) {
        gate_test_board_timer_set(gate_test_sweep.steps - gate_test_task_left);
    }
    if (gate_test_task_job == GATE_TEST_JOB_CASE) {
        /* No other interrupt while the stack pointer of the victim is wrong */
        gate_test_board_stop_interrupts();
    }
    /* The task has used no floating point from here on: its frames are the short ones again */
    __set_CONTROL(__get_CONTROL() & ~CONTROL_FPCA_Msk);
    __ISB();
    return gate_test_task_job;
}

gate_test_job_t gate_test_task_attacker_kernel(
    void)
{
    (void) gate_test_task_sleep_until_event(RTOS_WAIT_FOREVER);
    return gate_test_task_job;
}

void gate_test_task_sleep_kernel(
    void)
{
    (void) gate_test_task_sleep_until_event(RTOS_WAIT_FOREVER);
    if (gate_test_task_waits.waiting) {
        gate_test_task_waits.runs_stage++;
    }
    if (!gate_test_task_has_privilege()) {
        gate_test_task_waits.wrong++;
    }
}

void gate_test_task_wait_kernel(
    bool event)
{
    const rtos_tick_t start = rtos_tick_count();
    bool woken;

    gate_test_task_waits.event = event;
    gate_test_task_waits.waiting = true;
    gate_test_task_wake(gate_test_task_firmware_handle);
    woken = gate_test_task_sleep_until_event(event ? RTOS_WAIT_FOREVER : GATE_TEST_TASK_TIMEOUT_TICKS);
    gate_test_task_waits.waiting = false;

    if (!gate_test_task_has_privilege()) {
        gate_test_task_waits.wrong++;
    }
    if (woken) {
        gate_test_task_waits.events++;
    } else if (rtos_tick_count() - start >= GATE_TEST_TASK_TIMEOUT_TICKS) {
        gate_test_task_waits.timeouts++;
    }
}

/* A task of the firmware: always with privilege */
static void gate_test_task_firmware(
    void *storage)
{
    gate_test_task_waits.firmware_control = __get_CONTROL();

    (void) storage;
    for (;;) {
        (void) gate_test_task_sleep_until_event(RTOS_WAIT_FOREVER);
        if (!gate_test_task_has_privilege()) {
            gate_test_task_waits.wrong++;
        }
        /* Preempts this task */
        gate_test_task_wake(gate_test_task_helper_handle);
        if (!gate_test_task_has_privilege()) {
            gate_test_task_waits.wrong++;
        }
        if (gate_test_task_waits.waiting) {
            gate_test_task_waits.runs_firmware++;
        }
        if (gate_test_task_waits.event) {
            gate_test_task_wake(gate_test_task_victim_handle);
        }
    }
}

void gate_test_task_run_waits(
    void)
{
    static RTOS_TASK_MEMORY(GATE_TEST_TASK_WORDS) firmware;

    gate_test_task_create(
        &gate_test_task_helper_handle,
        gate_test_stage->helper_stack,
        gate_test_stage_helper,
        "helper",
        GATE_TEST_TASK_WORDS,
        GATE_TEST_TASK_PRIORITY_HELPER);
    rtos_task_create_system(
        &gate_test_task_firmware_handle,
        &firmware.tcb,
        firmware.stack,
        gate_test_task_firmware,
        NULL,
        "gate firmware",
        GATE_TEST_TASK_WORDS,
        GATE_TEST_TASK_PRIORITY_FIRMWARE);
    gate_test_log_println(
        "tasks: stage %lx firmware %lx",
        (unsigned long) gate_test_stage->helper_control,
        (unsigned long) gate_test_task_waits.firmware_control);

    gate_test_task_run(GATE_TEST_JOB_WAITS);
    gate_test_log_println(
        "waits: events %lu timeouts %lu stage %lu firmware %lu wrong %lu",
        (unsigned long) gate_test_task_waits.events,
        (unsigned long) gate_test_task_waits.timeouts,
        (unsigned long) gate_test_task_waits.runs_stage,
        (unsigned long) gate_test_task_waits.runs_firmware,
        (unsigned long) (gate_test_task_waits.wrong + gate_test_stage->waits_wrong));
}

/** Returns the cycles of GATE_TEST_TASK_ROUNDS changes to the attacker and back */
static uint32_t gate_test_task_measure_switches(
    void (*handler)(void))
{
    uint32_t cycles_min = UINT32_MAX;

    gate_test_fault_set_vector(GATE_TEST_TASK_PENDSV, handler);
    for (uint32_t i = 0; i < GATE_TEST_TASK_SERIES; i++) {
        const uint32_t start = DWT->CYCCNT;
        uint32_t cycles;

        for (uint32_t j = 0; j < GATE_TEST_TASK_ROUNDS; j++) {
            gate_test_task_wake(gate_test_task_attacker_handle);
            (void) gate_test_task_sleep_until_event(RTOS_WAIT_FOREVER);
        }
        cycles = DWT->CYCCNT - start;
        cycles_min = cycles < cycles_min ? cycles : cycles_min;
    }
    return cycles_min;
}

/*
 * The victim and the attacker wake each other, both in this body for the whole time. So both have privilege at each task
 * switch, and the handler of the port, which does not know about privilege, can run as well
 */
void gate_test_task_switch_kernel(
    bool leader)
{
    if (leader) {
        gate_test_task_switches_port = gate_test_task_measure_switches(xPortPendSVHandler);
        gate_test_task_switches_rule = gate_test_task_measure_switches(PendSV_Handler);
        gate_test_task_switches_end = true;
        gate_test_task_wake(gate_test_task_attacker_handle);
        return;
    }
    for (;;) {
        (void) gate_test_task_sleep_until_event(RTOS_WAIT_FOREVER);
        if (gate_test_task_switches_end) {
            return;
        }
        gate_test_task_wake(gate_test_task_victim_handle);
    }
}

void gate_test_task_run_switches(
    void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* The attacker first: it is in its body when the victim starts */
    gate_test_task_job = GATE_TEST_JOB_SWITCHES;
    gate_test_task_wake(gate_test_task_attacker_handle);
    gate_test_task_run(GATE_TEST_JOB_SWITCHES);
    gate_test_log_println(
        "switches: count %d port %lu rule %lu",
        2 * GATE_TEST_TASK_ROUNDS,
        (unsigned long) gate_test_task_switches_port,
        (unsigned long) gate_test_task_switches_rule);
}

/* With the rights of the kernel, a call would go to its function directly */
void gate_test_task_nested_kernel(
    void)
{
    (void) gate_enter(0, 0, 0, 0, GATE_RTOS_DELAY);
}
