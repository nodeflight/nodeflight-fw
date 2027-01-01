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
 * The control of the test: a task switch that saves CONTROL for each task and gives it back, instead of the rule of
 * gate.c. A task that is stopped in the exit of a gate, on a stack that its stage writes to, then continues with
 * privilege. The sweep has to see this. If it does not, its result for the real task switch means nothing.
 *
 * As the handler of the FreeRTOS port otherwise.
 */

#include "gate_test.h"

#define GATE_TEST_SWITCH_TASKS 8

typedef struct gate_test_switch_task_s {
    TaskHandle_t task;
    uint32_t npriv;
} gate_test_switch_task_t;

static gate_test_switch_task_t gate_test_switch_tasks[GATE_TEST_SWITCH_TASKS];

/** Returns the entry of the running task. A new one has privilege, see gate_test_switch_reset() */
static gate_test_switch_task_t *gate_test_switch_get(
    void)
{
    const TaskHandle_t task = xTaskGetCurrentTaskHandle();
    uint32_t i = 0;

    while (gate_test_switch_tasks[i].task != task && gate_test_switch_tasks[i].task != NULL) {
        i++;
        RTOS_ASSERT(i < GATE_TEST_SWITCH_TASKS);
    }
    gate_test_switch_tasks[i].task = task;
    return &gate_test_switch_tasks[i];
}

void gate_test_switch_reset(
    void)
{
    for (uint32_t i = 0; i < GATE_TEST_SWITCH_TASKS; i++) {
        gate_test_switch_tasks[i] = (gate_test_switch_task_t) {.task = NULL};
    }
}

__attribute__((used)) static void gate_test_switch_save(
    void)
{
    gate_test_switch_get()->npriv = __get_CONTROL() & CONTROL_nPRIV_Msk;
}

__attribute__((used)) static void gate_test_switch_restore(
    void)
{
    __set_CONTROL((__get_CONTROL() & ~CONTROL_nPRIV_Msk) | gate_test_switch_get()->npriv);
}

__attribute__((naked)) void gate_test_switch_saved(
    void)
{
    __asm volatile("mrs r0, psp                  \n"
                   "isb                          \n"
                   "movw r3, #:lower16:pxCurrentTCB \n"
                   "movt r3, #:upper16:pxCurrentTCB \n"
                   "ldr r2, [r3]                 \n"
                   "tst r14, #0x10               \n"
                   "it eq                        \n"
                   "vstmdbeq r0!, {s16-s31}      \n"
                   "stmdb r0!, {r4-r11, r14}     \n"
                   "str r0, [r2]                 \n"
                   "bl gate_test_switch_save     \n"
                   "mov r0, %[basepri]           \n"
                   "cpsid i                      \n"
                   "msr basepri, r0              \n"
                   "dsb                          \n"
                   "isb                          \n"
                   "cpsie i                      \n"
                   "bl vTaskSwitchContext        \n"
                   "mov r0, #0                   \n"
                   "msr basepri, r0              \n"
                   "bl gate_test_switch_restore  \n"
                   "movw r3, #:lower16:pxCurrentTCB \n"
                   "movt r3, #:upper16:pxCurrentTCB \n"
                   "ldr r2, [r3]                 \n"
                   "ldr r0, [r2]                 \n"
                   "ldmia r0!, {r4-r11, r14}     \n"
                   "tst r14, #0x10               \n"
                   "it eq                        \n"
                   "vldmiaeq r0!, {s16-s31}      \n"
                   "msr psp, r0                  \n"
                   "isb                          \n"
                   "bx r14                       \n"
                   :
                   : [basepri] "i"(configMAX_SYSCALL_INTERRUPT_PRIORITY));
}
