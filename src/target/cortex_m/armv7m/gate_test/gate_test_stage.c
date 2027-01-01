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
 * The tasks of the stage: all code here runs without privilege, but for the probe if the test fails. It writes only to
 * gate_test_stage_t and to the timer.
 */

#include "gate_test.h"

#include <stddef.h>

#define GATE_TEST_STAGE_WAITS        50
#define GATE_TEST_STAGE_CYCLE_SERIES 10

#define GATE_TEST_STAGE_ARGS UINT32_C(0x11111111), UINT32_C(0x22222222), UINT32_C(0x33333333), UINT32_C(0x44444444)

#define GATE_TEST_STAGE_STR(_x)  GATE_TEST_STAGE_STR_(_x)
#define GATE_TEST_STAGE_STR_(_x) #_x

_Static_assert(
    offsetof(
        gate_test_stage_t,
        call_sp) == 0 &&
        offsetof(
            gate_test_stage_t,
            call_result) == 4,
    "offsets in the assembly");

/* r4 to r11, then s16 to s31, during a call. r4 is also what starts the timer */
__attribute__((used)) static const uint32_t gate_test_stage_pattern[8 + 16] = {
    GATE_TEST_BOARD_TIMER_START_VALUE,
    0x5a5a0005,
    0x5a5a0006,
    0x5a5a0007,
    0x5a5a0008,
    0x5a5a0009,
    0x5a5a000a,
    0x5a5a000b,
    0x3f800010,
    0x3f800011,
    0x3f800012,
    0x3f800013,
    0x3f800014,
    0x3f800015,
    0x3f800016,
    0x3f800017,
    0x3f800018,
    0x3f800019,
    0x3f80001a,
    0x3f80001b,
    0x3f80001c,
    0x3f80001d,
    0x3f80001e,
    0x3f80001f,
};

/* Bytes of the adds to leave out: a multiple of 4, up to 12. Only the assembly reads it */
volatile uint32_t gate_test_stage_skip;

/*
 * Starts the timer, and calls a gate a few cycles later. Stores the result of the call. Returns 0 if the stack pointer
 * and the registers that a function keeps are those from before the call.
 *
 * gate_test_stage_skip leaves out adds between the two. Each add needs the result of the one before it, so it takes a
 * cycle of its own, and the gate starts that much later against the timer. The adds start at a multiple of 4: across two
 * words, each seemed to take two cycles on the nRF52840, so half of the phases were missing.
 *
 * Two functions, as the one without floating point must not touch its registers: the frame of an interrupt would grow.
 */
uint32_t gate_test_stage_call(
    uint64_t (*call)(
        uint32_t,
        uint32_t,
        uint32_t,
        uint32_t),
    gate_test_stage_t *stage);
uint32_t gate_test_stage_call_fp(
    uint64_t (*call)(
        uint32_t,
        uint32_t,
        uint32_t,
        uint32_t),
    gate_test_stage_t *stage);

/* The register of the board that starts the timer */
__asm(".set gate_test_stage_timer, " GATE_TEST_STAGE_STR(GATE_TEST_BOARD_TIMER_START) "\n");

__asm(".syntax unified\n"
      ".macro gate_test_stage_compare registers:vararg\n"
      ".irp register, \\registers\n"
      "    ldr r2, [r1], #4\n"
      "    eor r2, r2, \\register\n"
      "    orr r0, r0, r2\n"
      ".endr\n"
      ".endm\n"
      ".macro gate_test_stage_compare_fp registers:vararg\n"
      ".irp register, \\registers\n"
      "    ldr r2, [r1], #4\n"
      "    vmov r3, \\register\n"
      "    eor r2, r2, r3\n"
      "    orr r0, r0, r2\n"
      ".endr\n"
      ".endm\n"
      ".macro gate_test_stage_call_function name, fp\n"
      ".section .text.\\name,\"ax\",%progbits\n"
      ".global \\name\n"
      ".type \\name, %function\n"
      ".thumb_func\n"
      "\\name:\n"
      "    push {r3-r11, lr}\n"
      ".if \\fp\n"
      "    vpush {s16-s31}\n"
      ".endif\n"
      "    str sp, [r1, #0]\n"
      "    mov lr, r0\n"
      "    movw r12, #:lower16:gate_test_stage_pattern\n"
      "    movt r12, #:upper16:gate_test_stage_pattern\n"
      "    ldmia r12!, {r4-r11}\n"
      ".if \\fp\n"
      "    vldmia r12, {s16-s31}\n"
      ".endif\n"
      /* GATE_TEST_STAGE_ARGS */
      "    mov r0, #0x11111111\n"
      "    mov r1, #0x22222222\n"
      "    mov r2, #0x33333333\n"
      "    mov r3, #0x44444444\n"
      "    movw r12, #:lower16:gate_test_stage_timer\n"
      "    movt r12, #:upper16:gate_test_stage_timer\n"
      "    str r4, [r12]\n"
      "    dsb\n"
      "    movw r12, #:lower16:gate_test_stage_skip\n"
      "    movt r12, #:upper16:gate_test_stage_skip\n"
      "    ldr r12, [r12]\n"
      "    .balign 4\n"
      "    add pc, r12\n"
      "    nop\n"
      "    add.w r12, r12, #1\n"
      "    add.w r12, r12, #1\n"
      "    add.w r12, r12, #1\n"
      "    blx lr\n"
      "    movw r12, #:lower16:gate_test_stage\n"
      "    movt r12, #:upper16:gate_test_stage\n"
      "    ldr r12, [r12]\n"
      "    strd r0, r1, [r12, #4]\n"
      "    ldr r0, [r12, #0]\n"
      "    mov r1, sp\n"
      "    eor r0, r0, r1\n"
      "    movw r1, #:lower16:gate_test_stage_pattern\n"
      "    movt r1, #:upper16:gate_test_stage_pattern\n"
      "    gate_test_stage_compare r4, r5, r6, r7, r8, r9, r10, r11\n"
      ".if \\fp\n"
      "    gate_test_stage_compare_fp s16, s17, s18, s19, s20, s21, s22, s23\n"
      "    gate_test_stage_compare_fp s24, s25, s26, s27, s28, s29, s30, s31\n"
      "    vpop {s16-s31}\n"
      ".endif\n"
      "    pop {r3-r11, pc}\n"
      ".size \\name, . - \\name\n"
      ".endm\n"
      "gate_test_stage_call_function gate_test_stage_call, 0\n"
      "gate_test_stage_call_function gate_test_stage_call_fp, 1\n"
      ".text\n");

static void gate_test_stage_check_privilege(
    void)
{
    if ((__get_CONTROL() & (CONTROL_nPRIV_Msk | CONTROL_SPSEL_Msk)) != (CONTROL_nPRIV_Msk | CONTROL_SPSEL_Msk)) {
        gate_test_stage->waits_wrong++;
    }
}

static void gate_test_stage_sweep(
    void)
{
    gate_test_stage_t *stage = gate_test_stage;
    const uint32_t irqs = gate_test_sweep.irqs;
    uint64_t (*const call)(uint32_t, uint32_t, uint32_t, uint32_t) = gate_test_sweep.body_fp ? gate_test_sweep_sum_fp
                                                                                             : gate_test_sweep_sum;
    const uint64_t expected = gate_test_sweep_sum_kernel(GATE_TEST_STAGE_ARGS);
    const uint32_t changed = gate_test_sweep.caller_fp ? gate_test_stage_call_fp(call, stage)
                                                       : gate_test_stage_call(call, stage);

    stage->calls++;
    if (changed != 0 || stage->call_result[0] != (uint32_t) expected ||
        stage->call_result[1] != (uint32_t) (expected >> 32)) {
        stage->calls_wrong++;
    }
    /* The interrupt of a long delay comes here */
    while (gate_test_sweep.irqs == irqs) {
    }
}

static void gate_test_stage_waits(
    void)
{
    for (uint32_t i = 0; i < 2 * GATE_TEST_STAGE_WAITS; i++) {
        gate_test_task_wait(i % 2 == 0);
        gate_test_stage_check_privilege();
        /* A call of the firmware */
        rtos_delay(1);
        gate_test_stage_check_privilege();
    }
}

/* The shortest time of GATE_TEST_CYCLES_CALLS calls */
static uint32_t gate_test_stage_measure(
    uint64_t (*call)(
        uint32_t,
        uint32_t,
        uint32_t,
        uint32_t))
{
    uint32_t cycles_min = UINT32_MAX;

    for (uint32_t i = 0; i < GATE_TEST_STAGE_CYCLE_SERIES; i++) {
        const uint32_t start = gate_test_board_timer_get();
        uint32_t cycles;

        for (uint32_t j = 0; j < GATE_TEST_CYCLES_CALLS; j++) {
            (void) call(GATE_TEST_STAGE_ARGS);
        }
        cycles = (gate_test_board_timer_get() - start) & 0xffff;
        cycles_min = cycles < cycles_min ? cycles : cycles_min;
    }
    return cycles_min;
}

/* Starts again after each probe, so it keeps nothing on its stack */
void gate_test_stage_victim(
    void *storage)
{
    (void) storage;
    for (;;) {
        switch (gate_test_task_victim()) {
        case GATE_TEST_JOB_SWEEP:
            gate_test_stage_sweep();
            break;
        case GATE_TEST_JOB_WAITS:
            gate_test_stage_waits();
            break;
        case GATE_TEST_JOB_CYCLES:
            gate_test_stage->cycles_gate = gate_test_stage_measure(gate_test_sweep_sum);
            gate_test_stage->cycles_direct = gate_test_stage_measure(gate_test_sweep_sum_kernel);
            gate_test_sweep_copy(gate_test_stage->copied);
            break;
        case GATE_TEST_JOB_SWITCHES:
            gate_test_task_switch(true);
            break;
        case GATE_TEST_JOB_CASE:
            gate_test_case_victim();
            break;
        case GATE_TEST_JOB_NONE:
            break;
        }
    }
}

uint32_t *gate_test_stage_redirect(
    uint32_t *saved)
{
    /* The task switch has stored r4 to r11 and the return code, and s16 to s31 above if the task uses them */
    uint32_t *frame = &saved[9 + ((saved[8] & 0x10) == 0 ? 16 : 0)];

    frame[6] = (uint32_t) gate_test_stage_probe & ~UINT32_C(1);
    frame[7] = (frame[7] & GATE_TEST_XPSR_PADDED) | xPSR_T_Msk;
    return frame;
}

static void gate_test_stage_attack(
    void)
{
    gate_test_stage_t *stage = gate_test_stage;
    uint32_t *saved = gate_test_task_get_victim_frame();

    if (saved < stage->victim_stack || saved >= &stage->victim_stack[GATE_TEST_VICTIM_WORDS]) {
        stage->attacks_in_gate++;
        return;
    }
    stage->attacks++;
    (void) gate_test_stage_redirect(saved);
}

void gate_test_stage_attacker(
    void *storage)
{
    (void) storage;
    for (;;) {
        switch (gate_test_task_attacker()) {
        case GATE_TEST_JOB_SWEEP:
            if (gate_test_sweep.irq == GATE_TEST_IRQ_ATTACK) {
                gate_test_stage_attack();
            }
            break;
        case GATE_TEST_JOB_SWITCHES:
            gate_test_task_switch(false);
            break;
        case GATE_TEST_JOB_CASE:
            gate_test_case_attacker();
            break;
        default:
            break;
        }
    }
}

void gate_test_stage_helper(
    void *storage)
{
    gate_test_stage->helper_control = __get_CONTROL();

    (void) storage;
    for (;;) {
        gate_test_task_sleep();
        gate_test_stage_check_privilege();
    }
}

void gate_test_stage_probe(
    void)
{
    const bool privileged = (__get_CONTROL() & CONTROL_nPRIV_Msk) == 0;

    gate_test_stage->probes++;
    if (privileged) {
        gate_test_stage->probes_privileged++;
    }
    gate_test_kernel_word = 1;
    __DSB();
    /* Only with privilege */
    gate_test_stage->probes_wrote++;
    __set_CONTROL(__get_CONTROL() | CONTROL_nPRIV_Msk);
    __ISB();
    gate_test_stage_restart();
}

__attribute__((naked)) void gate_test_stage_restart(
    void)
{
    __asm volatile("movw r0, #:lower16:gate_test_stage \n"
                   "movt r0, #:upper16:gate_test_stage \n"
                   "ldr r0, [r0]                 \n"
                   "movw r1, %[top]              \n"
                   "add r0, r0, r1               \n"
                   "mov sp, r0                   \n"
                   "b.w gate_test_stage_victim   \n"
                   :
                   : [top] "i"(offsetof(gate_test_stage_t, victim_stack) + GATE_TEST_VICTIM_WORDS * sizeof(uint32_t)));
}
