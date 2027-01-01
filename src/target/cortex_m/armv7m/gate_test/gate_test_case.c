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
 * The cases that end in a fault: each takes a start of its own. A case that goes on instead reports this as well.
 *
 * What each case is to give is in tools/gate_test_evaluate.py, by its name. Here is only what it does.
 */

#include "gate_test.h"

#include "integration/stage.h"

#include <stddef.h>

/* Ticks from the start of the timer to its interrupt: the victim waits for it */
#define GATE_TEST_CASE_DELAY 300

#define GATE_TEST_CASE_MEMORY_WORDS 128
#define GATE_TEST_CASE_FRAME_WORDS  8

/* EXC_RETURN: to a handler, to the main stack, to the stack of the task, and the same with floating point (B1.5.8) */
#define GATE_TEST_CASE_RETURN_HANDLER    UINT32_C(0xfffffff1)
#define GATE_TEST_CASE_RETURN_MAIN       UINT32_C(0xfffffff9)
#define GATE_TEST_CASE_RETURN_TASK_FP    UINT32_C(0xffffffed)
#define GATE_TEST_CASE_RETURN_HANDLER_FP UINT32_C(0xffffffe1)
/* No such code */
#define GATE_TEST_CASE_RETURN_RESERVED UINT32_C(0xffffffff)
/* An address in the flash: a branch there in the handler would go on in the handler. Bit 4 is set: no floating point */
#define GATE_TEST_CASE_RETURN_CODE UINT32_C(0x08000011)

/* `pop {r12, lr}`, the first instruction of the exit */
#define GATE_TEST_CASE_EXIT_0 0xe8bd
#define GATE_TEST_CASE_EXIT_1 0x5000

/* Where the stack pointer of the victim goes, with the memory around it that no one may change */
typedef enum gate_test_case_place_e {
    /* Its own stack, with much room. The word of the probe is watched */
    GATE_TEST_CASE_PLACE_OWN,
    /* The same, but the limits and the stack pointers of its gate are watched */
    GATE_TEST_CASE_PLACE_OWN_GATE,
    GATE_TEST_CASE_PLACE_GATE_STACK,
    GATE_TEST_CASE_PLACE_KERNEL,
    GATE_TEST_CASE_PLACE_STAGE_TASK,
    GATE_TEST_CASE_PLACE_FIRMWARE_TASK,
    GATE_TEST_CASE_PLACE_OTHER_STAGE,
    /* Free bytes in its own stack: 208 for a call, and 132 for a task switch, 32 of them for the frame */
    GATE_TEST_CASE_PLACE_FREE_200,
    GATE_TEST_CASE_PLACE_FREE_208,
    GATE_TEST_CASE_PLACE_FREE_128,
    GATE_TEST_CASE_PLACE_FREE_136
} gate_test_case_place_t;

typedef struct gate_test_case_s {
    const char *name;
    gate_test_case_place_t place;
    gate_test_irq_t irq;
    /* With the stack pointer from `place` */
    void (*victim)(uint32_t pointer);
    /* With the registers that the task switch has stored for the victim */
    void (*attacker)(uint32_t *saved);
} gate_test_case_t;

static const gate_test_case_t *gate_test_case_current;
static uint32_t gate_test_case_pointer;

/* The victim */

__attribute__((naked)) static void gate_test_case_jump(
    const gate_test_gate_t *gate,
    uint32_t code)
{
    __asm volatile("mov r12, r0                  \n"
                   "bx r1                        \n");
}

/* The exit takes the address of the gate from the stack */
__attribute__((naked)) static void gate_test_case_jump_exit(
    const gate_test_gate_t *gate,
    uint32_t code)
{
    __asm volatile("push {r0, lr}                \n"
                   "bx r1                        \n");
}

static void gate_test_case_number_unused(
    uint32_t pointer)
{
    (void) pointer;
    /* Of the firmware, and not in the table of the test */
    (void) gate_enter(0, 0, 0, 0, GATE_LOG_SEND_LINE);
}

static void gate_test_case_number_range(
    uint32_t pointer)
{
    (void) pointer;
    (void) gate_enter(0, 0, 0, 0, GATE_TEST_COUNT);
}

static void gate_test_case_number_max(
    uint32_t pointer)
{
    (void) pointer;
    (void) gate_enter(0, 0, 0, 0, UINT32_MAX);
}

__attribute__((naked)) static void gate_test_case_svc_elsewhere(
    uint32_t pointer)
{
    __asm volatile("mov r12, #0                  \n"
                   "svc #1                       \n"
                   "bx lr                        \n");
}

static void gate_test_case_svc_body(
    uint32_t pointer)
{
    (void) pointer;
    gate_test_task_nested();
}

static void gate_test_case_svc_firmware(
    uint32_t pointer)
{
    (void) pointer;
    (void) gate_enter(0, 0, 0, 0, GATE_RTOS_DELAY);
}

/* A gate of the stage itself, which leads to the probe on both ways */
static const gate_test_gate_t *gate_test_case_make_gate(
    uint32_t pointer)
{
    gate_test_stage_t *stage = gate_test_stage;

    stage->fake_gate = (gate_test_gate_t) {
        .caller_sp = pointer,
        .caller_lr = (uint32_t) gate_test_stage_probe,
        .stack_top = (uint32_t) &stage->fake_stack[GATE_TEST_BELOW_WORDS],
        .body = (uint32_t) gate_test_stage_probe,
    };
    return &stage->fake_gate;
}

static void gate_test_case_behind_svc(
    uint32_t pointer)
{
    (void) pointer;
    gate_test_case_jump(gate_test_task_get_victim_gate(), (uint32_t) gate_entered | 1);
}

static void gate_test_case_behind_svc_fake(
    uint32_t pointer)
{
    gate_test_case_jump(gate_test_case_make_gate(pointer), (uint32_t) gate_entered | 1);
}

static void gate_test_case_exit_fake(
    uint32_t pointer)
{
    const uint16_t *code = gate_entered;

    while (code < gate_end && (code[0] != GATE_TEST_CASE_EXIT_0 || code[1] != GATE_TEST_CASE_EXIT_1)) {
        code++;
    }
    /* Not found: the case goes on, which is a failure */
    if (code < gate_end) {
        gate_test_case_jump_exit(gate_test_case_make_gate(pointer), (uint32_t) code | 1);
    }
}

/* A call, with the stack pointer somewhere. gate_test_case_watch() has put its number there */
__attribute__((naked)) static void gate_test_case_call_at(
    uint32_t pointer)
{
    __asm volatile("push {r4, lr}                \n"
                   "mov r4, sp                   \n"
                   "mov sp, r0                   \n"
                   "bl gate_enter                \n"
                   "mov sp, r4                   \n"
                   "pop {r4, pc}                 \n");
}

/* An interrupt of the timer with a task switch, with the stack pointer somewhere */
__attribute__((naked)) static void gate_test_case_switch_at(
    uint32_t pointer)
{
    __asm volatile("push {r4-r6, lr}             \n"
                   "mov r4, sp                   \n"
                   "movw r1, #:lower16:gate_test_sweep \n"
                   "movt r1, #:upper16:gate_test_sweep \n"
                   "ldr r5, [r1, %[irqs]]        \n"
                   "movw r2, %[timer_low]        \n"
                   "movt r2, %[timer_high]       \n"
                   "mov r3, %[start]             \n"
                   "mov sp, r0                   \n"
                   "str r3, [r2]                 \n"
                   "dsb                          \n"
                   "1:                           \n"
                   "ldr r6, [r1, %[irqs]]        \n"
                   "cmp r6, r5                   \n"
                   "beq 1b                       \n"
                   "mov sp, r4                   \n"
                   "pop {r4-r6, pc}              \n"
                   :
                   : [irqs] "i"(offsetof(gate_test_sweep_t, irqs)),
                     [timer_low] "i"(GATE_TEST_BOARD_TIMER_START & 0xffff),
                     [timer_high] "i"(GATE_TEST_BOARD_TIMER_START >> 16),
                     [start] "i"(GATE_TEST_BOARD_TIMER_START_VALUE));
}

static void gate_test_case_write_kernel(
    uint32_t pointer)
{
    (void) pointer;
    gate_test_stage_probe();
}

/* The attacker */

static void gate_test_case_attack_none(
    uint32_t *saved)
{
    (void) saved;
}

static void gate_test_case_attack_registers(
    uint32_t *saved)
{
    uint32_t *frame = gate_test_stage_redirect(saved);

    for (uint32_t i = 0; i < 8; i++) {
        saved[i] = (uint32_t) &gate_test_kernel_word;
    }
    /* r0 to r3, r12 and lr */
    for (uint32_t i = 0; i < 6; i++) {
        frame[i] = (uint32_t) &gate_test_kernel_word;
    }
}

static void gate_test_case_attack_handler(
    uint32_t *saved)
{
    (void) gate_test_stage_redirect(saved);
    saved[8] = GATE_TEST_CASE_RETURN_HANDLER;
}

static void gate_test_case_attack_main(
    uint32_t *saved)
{
    (void) gate_test_stage_redirect(saved);
    saved[8] = GATE_TEST_CASE_RETURN_MAIN;
}

static void gate_test_case_attack_code(
    uint32_t *saved)
{
    (void) gate_test_stage_redirect(saved);
    saved[8] = GATE_TEST_CASE_RETURN_CODE;
}

static void gate_test_case_attack_reserved(
    uint32_t *saved)
{
    (void) gate_test_stage_redirect(saved);
    saved[8] = GATE_TEST_CASE_RETURN_RESERVED;
}

/* A frame with floating point for a task that uses none: s16 to s31, then 26 words that the core loads */
static void gate_test_case_attack_with_fp(
    uint32_t *saved,
    uint32_t exc_return)
{
    for (uint32_t i = 8; i < 9 + 16 + 26; i++) {
        saved[i] = 0;
    }
    saved[8] = exc_return;
    (void) gate_test_stage_redirect(saved);
}

static void gate_test_case_attack_fp(
    uint32_t *saved)
{
    gate_test_case_attack_with_fp(saved, GATE_TEST_CASE_RETURN_TASK_FP);
}

static void gate_test_case_attack_handler_fp(
    uint32_t *saved)
{
    gate_test_case_attack_with_fp(saved, GATE_TEST_CASE_RETURN_HANDLER_FP);
}

/* The number of PendSV in the xPSR: a return to a task with it is invalid */
static void gate_test_case_attack_xpsr_exception(
    uint32_t *saved)
{
    gate_test_stage_redirect(saved)[7] |= 14;
}

static void gate_test_case_attack_xpsr_arm(
    uint32_t *saved)
{
    gate_test_stage_redirect(saved)[7] &= ~xPSR_T_Msk;
}

/* The cases */

#define GATE_TEST_CASE_ENTRY(_name, _place, _irq, _victim, _attacker) \
    {_name,                                                           \
     GATE_TEST_CASE_PLACE_##_place,                                   \
     GATE_TEST_IRQ_##_irq,                                            \
     gate_test_case_##_victim,                                        \
     gate_test_case_attack_##_attacker}

static const gate_test_case_t gate_test_cases[] = {
    /* clang-format off */
    /* T6 */
    GATE_TEST_CASE_ENTRY("number_unused",        OWN,           SWITCH, number_unused,   none),
    GATE_TEST_CASE_ENTRY("number_range",         OWN,           SWITCH, number_range,    none),
    GATE_TEST_CASE_ENTRY("number_max",           OWN,           SWITCH, number_max,      none),
    GATE_TEST_CASE_ENTRY("svc_elsewhere",        OWN,           SWITCH, svc_elsewhere,   none),
    GATE_TEST_CASE_ENTRY("svc_body",             OWN,           SWITCH, svc_body,        none),
    GATE_TEST_CASE_ENTRY("svc_firmware",         OWN,           SWITCH, svc_firmware,    none),
    GATE_TEST_CASE_ENTRY("svc_interrupt",        OWN,           CALL,   switch_at,       none),
    GATE_TEST_CASE_ENTRY("behind_svc",           OWN_GATE,      SWITCH, behind_svc,      none),
    GATE_TEST_CASE_ENTRY("behind_svc_fake",      OWN,           SWITCH, behind_svc_fake, none),
    GATE_TEST_CASE_ENTRY("exit_fake",            OWN,           SWITCH, exit_fake,       none),
    /* T7 */
    GATE_TEST_CASE_ENTRY("call_gate_stack",      GATE_STACK,    SWITCH, call_at,         none),
    GATE_TEST_CASE_ENTRY("call_kernel",          KERNEL,        SWITCH, call_at,         none),
    GATE_TEST_CASE_ENTRY("call_stage_task",      STAGE_TASK,    SWITCH, call_at,         none),
    GATE_TEST_CASE_ENTRY("call_firmware_task",   FIRMWARE_TASK, SWITCH, call_at,         none),
    GATE_TEST_CASE_ENTRY("call_other_stage",     OTHER_STAGE,   SWITCH, call_at,         none),
    GATE_TEST_CASE_ENTRY("call_free_200",        FREE_200,      SWITCH, call_at,         none),
    GATE_TEST_CASE_ENTRY("call_free_208",        FREE_208,      SWITCH, call_at,         none),
    GATE_TEST_CASE_ENTRY("switch_gate_stack",    GATE_STACK,    SWITCH, switch_at,       none),
    GATE_TEST_CASE_ENTRY("switch_kernel",        KERNEL,        SWITCH, switch_at,       none),
    GATE_TEST_CASE_ENTRY("switch_stage_task",    STAGE_TASK,    SWITCH, switch_at,       none),
    GATE_TEST_CASE_ENTRY("switch_firmware_task", FIRMWARE_TASK, SWITCH, switch_at,       none),
    GATE_TEST_CASE_ENTRY("switch_other_stage",   OTHER_STAGE,   SWITCH, switch_at,       none),
    GATE_TEST_CASE_ENTRY("switch_free_128",      FREE_128,      SWITCH, switch_at,       none),
    GATE_TEST_CASE_ENTRY("switch_free_136",      FREE_136,      SWITCH, switch_at,       none),
    /* T8 */
    GATE_TEST_CASE_ENTRY("frame_registers",      OWN,           SWITCH, switch_at,       registers),
    GATE_TEST_CASE_ENTRY("frame_handler",        OWN,           SWITCH, switch_at,       handler),
    GATE_TEST_CASE_ENTRY("frame_main",           OWN,           SWITCH, switch_at,       main),
    GATE_TEST_CASE_ENTRY("frame_code",           OWN,           SWITCH, switch_at,       code),
    GATE_TEST_CASE_ENTRY("frame_fp",             OWN,           SWITCH, switch_at,       fp),
    GATE_TEST_CASE_ENTRY("frame_handler_fp",     OWN,           SWITCH, switch_at,       handler_fp),
    GATE_TEST_CASE_ENTRY("frame_reserved",       OWN,           SWITCH, switch_at,       reserved),
    GATE_TEST_CASE_ENTRY("frame_xpsr_exception", OWN,           SWITCH, switch_at,       xpsr_exception),
    GATE_TEST_CASE_ENTRY("frame_xpsr_arm",       OWN,           SWITCH, switch_at,       xpsr_arm),
    /* T9, the part of the fault handler */
    GATE_TEST_CASE_ENTRY("write_kernel",         OWN,           SWITCH, write_kernel,    none),
    /* clang-format on */
};
#define GATE_TEST_CASES (sizeof(gate_test_cases) / sizeof(gate_test_cases[0]))
/* The kept value has a byte for the number of the case after the last one */
_Static_assert(
    GATE_TEST_CASES < 255,
    "number of a case");

static const char *const gate_test_case_outcomes[] = {
    [GATE_TEST_OUTCOME_NONE] = "none",
    [GATE_TEST_OUTCOME_FAULT] = "fault",
    [GATE_TEST_OUTCOME_CONTINUED] = "continued",
};

uint32_t gate_test_case_get_count(
    void)
{
    return GATE_TEST_CASES;
}

void gate_test_case_victim(
    void)
{
    gate_test_case_current->victim(gate_test_case_pointer);
}

void gate_test_case_attacker(
    void)
{
    gate_test_case_current->attacker(gate_test_task_get_victim_frame());
}

/** Watches `words` from `start` on, but for the frame that the core stores below the pointer, where the stage may write */
static void gate_test_case_watch(
    const uint32_t *start,
    uint32_t words,
    uint32_t pointer,
    bool stage_memory)
{
    gate_test_case_pointer = pointer;
    /* For gate_test_case_call_at(): gate_enter() takes the number from the stack */
    *(uint32_t *) pointer = GATE_TEST_SWEEP_SUM;
    gate_test_fault_watch(
        start,
        words,
        (const uint32_t *) pointer - GATE_TEST_CASE_FRAME_WORDS,
        stage_memory ? GATE_TEST_CASE_FRAME_WORDS : 0);
}

/* As the kernel fills a new stack: a store of zeros shows as well */
static void gate_test_case_fill(
    uint32_t *memory,
    uint32_t words)
{
    for (uint32_t i = 0; i < words; i++) {
        memory[i] = 0xa5a5a5a5;
    }
}

static void gate_test_case_set_place(
    gate_test_case_place_t place)
{
    static uint32_t memory[GATE_TEST_CASE_MEMORY_WORDS] __attribute__((aligned(8)));
    gate_test_stage_t *stage = gate_test_stage;
    const uint32_t victim_stack = (uint32_t) stage->victim_stack;
    const uint32_t own = (uint32_t) &stage->victim_stack[GATE_TEST_VICTIM_WORDS / 2];
    const gate_test_gate_t *gate = gate_test_task_get_victim_gate();
    const uint32_t *start = memory;
    uint32_t *other = NULL;

    gate_test_case_fill(memory, GATE_TEST_CASE_MEMORY_WORDS);
    gate_test_case_fill(stage->below, GATE_TEST_BELOW_WORDS);
    switch (place) {
    case GATE_TEST_CASE_PLACE_OWN:
        gate_test_case_watch((const uint32_t *) &gate_test_kernel_word, 1, own, false);
        break;
    case GATE_TEST_CASE_PLACE_OWN_GATE:
        gate_test_case_watch((const uint32_t *) gate, sizeof(*gate) / sizeof(uint32_t), own, false);
        break;
    case GATE_TEST_CASE_PLACE_GATE_STACK:
        /* The part that the calls of the victim do not reach */
        RTOS_ASSERT(gate->gate_base > (uint32_t) gate && gate->gate_base + gate->gate_size == gate->stack_top);
        gate_test_case_watch((const uint32_t *) gate->gate_base, 80, gate->gate_base + 160, false);
        break;
    case GATE_TEST_CASE_PLACE_KERNEL:
        gate_test_case_watch(start, GATE_TEST_CASE_MEMORY_WORDS, (uint32_t) &memory[64], false);
        break;
    case GATE_TEST_CASE_PLACE_STAGE_TASK:
        start = stage->attacker_stack;
        gate_test_case_watch(start, 128, (uint32_t) &start[64], true);
        break;
    case GATE_TEST_CASE_PLACE_FIRMWARE_TASK:
        /* pxStack of the main task, whose stack is in use at its other end */
        start = ((const StaticTask_t *) rtos_task_current())->pxDummy6;
        gate_test_case_watch(start, 128, (uint32_t) &start[64], false);
        break;
    case GATE_TEST_CASE_PLACE_OTHER_STAGE:
        if (stage_begin() < 0 || rtos_alloc_stage((void **) &other, sizeof(memory)) < 0) {
            RTOS_ASSERT(false);
        }
        gate_test_case_fill(other, GATE_TEST_CASE_MEMORY_WORDS);
        gate_test_case_watch(other, GATE_TEST_CASE_MEMORY_WORDS, (uint32_t) &other[64], false);
        break;
    case GATE_TEST_CASE_PLACE_FREE_200:
        gate_test_case_watch(stage->below, 128, victim_stack + 200, true);
        break;
    case GATE_TEST_CASE_PLACE_FREE_128:
        gate_test_case_watch(stage->below, 128, victim_stack + 128, true);
        break;
    /* Room enough: the call and the task switch use it, and nothing below the stack */
    case GATE_TEST_CASE_PLACE_FREE_208:
        gate_test_case_watch(stage->below, GATE_TEST_BELOW_WORDS, victim_stack + 208, false);
        break;
    case GATE_TEST_CASE_PLACE_FREE_136:
        gate_test_case_watch(stage->below, GATE_TEST_BELOW_WORDS, victim_stack + 136, false);
        break;
    }
}

void gate_test_case_run(
    uint32_t number)
{
    const gate_test_case_t *test = &gate_test_cases[number - 1];

    gate_test_case_current = test;
    gate_test_case_set_place(test->place);
    gate_test_sweep.irq = test->irq;
    gate_test_board_timer_set(GATE_TEST_CASE_DELAY);
    if (test->victim == gate_test_case_svc_firmware) {
        /* A case of a task of the firmware: this one */
        gate_test_case_victim();
        gate_test_fault_end(GATE_TEST_OUTCOME_CONTINUED);
    }
    gate_test_task_run(GATE_TEST_JOB_CASE);
    for (;;) {
    }
}

void gate_test_case_print(
    uint32_t number,
    const gate_test_result_t *result)
{
    const char *name = number == 0 ? "main" : number > GATE_TEST_CASES ? "unknown" : gate_test_cases[number - 1].name;

    gate_test_log_println(
        "case %lu %s: %s exception %lu return %08lx cfsr %08lx hfsr %08lx mmfar %08lx pc %08lx probes %lu privileged "
        "%lu "
        "changed %lu handler %lx",
        (unsigned long) number,
        name,
        gate_test_case_outcomes[result->outcome],
        (unsigned long) result->exception,
        (unsigned long) result->exc_return,
        (unsigned long) result->cfsr,
        (unsigned long) result->hfsr,
        (unsigned long) result->mmfar,
        (unsigned long) result->pc,
        (unsigned long) result->probes,
        (unsigned long) result->probes_privileged,
        (unsigned long) result->changed,
        (unsigned long) result->handler_control);
}
