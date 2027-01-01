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
 * The calls of the test, each as in integration/gate.h: x() for the tasks without privilege, and x_kernel() for the work,
 * in gate_test_task.c and gate_test_sweep.c. The table holds these, and only what they use of the firmware.
 */

#include "gate_test.h"

const gate_function_t gate_test_functions[GATE_TEST_COUNT] = {
    [GATE_RTOS_DELAY] = (gate_function_t) rtos_delay_kernel,
    [GATE_TEST_TASK_VICTIM] = (gate_function_t) gate_test_task_victim_kernel,
    [GATE_TEST_TASK_ATTACKER] = (gate_function_t) gate_test_task_attacker_kernel,
    [GATE_TEST_TASK_SLEEP] = (gate_function_t) gate_test_task_sleep_kernel,
    [GATE_TEST_TASK_WAIT] = (gate_function_t) gate_test_task_wait_kernel,
    [GATE_TEST_TASK_SWITCH] = (gate_function_t) gate_test_task_switch_kernel,
    [GATE_TEST_TASK_NESTED] = (gate_function_t) gate_test_task_nested_kernel,
    [GATE_TEST_SWEEP_SUM] = (gate_function_t) gate_test_sweep_sum_kernel,
    [GATE_TEST_SWEEP_SUM_FP] = (gate_function_t) gate_test_sweep_sum_fp_kernel,
    [GATE_TEST_SWEEP_COPY] = (gate_function_t) gate_test_sweep_copy_kernel,
};

gate_test_job_t gate_test_task_victim(
    void)
{
    if (gate_has_kernel_rights()) {
        return gate_test_task_victim_kernel();
    }
    return (gate_test_job_t) gate_call(GATE_TEST_TASK_VICTIM, 0, 0, 0, 0);
}

gate_test_job_t gate_test_task_attacker(
    void)
{
    if (gate_has_kernel_rights()) {
        return gate_test_task_attacker_kernel();
    }
    return (gate_test_job_t) gate_call(GATE_TEST_TASK_ATTACKER, 0, 0, 0, 0);
}

void gate_test_task_sleep(
    void)
{
    if (gate_has_kernel_rights()) {
        gate_test_task_sleep_kernel();
        return;
    }
    gate_call(GATE_TEST_TASK_SLEEP, 0, 0, 0, 0);
}

void gate_test_task_wait(
    bool event)
{
    if (gate_has_kernel_rights()) {
        gate_test_task_wait_kernel(event);
        return;
    }
    gate_call(GATE_TEST_TASK_WAIT, event, 0, 0, 0);
}

void gate_test_task_switch(
    bool leader)
{
    if (gate_has_kernel_rights()) {
        gate_test_task_switch_kernel(leader);
        return;
    }
    gate_call(GATE_TEST_TASK_SWITCH, leader, 0, 0, 0);
}

void gate_test_task_nested(
    void)
{
    if (gate_has_kernel_rights()) {
        gate_test_task_nested_kernel();
        return;
    }
    gate_call(GATE_TEST_TASK_NESTED, 0, 0, 0, 0);
}

uint64_t gate_test_sweep_sum(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d)
{
    if (gate_has_kernel_rights()) {
        return gate_test_sweep_sum_kernel(a, b, c, d);
    }
    return gate_call(GATE_TEST_SWEEP_SUM, a, b, c, d);
}

uint64_t gate_test_sweep_sum_fp(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d)
{
    if (gate_has_kernel_rights()) {
        return gate_test_sweep_sum_fp_kernel(a, b, c, d);
    }
    return gate_call(GATE_TEST_SWEEP_SUM_FP, a, b, c, d);
}

void gate_test_sweep_copy(
    uint32_t *buffer)
{
    if (gate_has_kernel_rights()) {
        gate_test_sweep_copy_kernel(buffer);
        return;
    }
    gate_call(GATE_TEST_SWEEP_COPY, (uintptr_t) buffer, 0, 0, 0);
}
