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
 * The gates of integration/gate.h and the task switch, for the ARMv7-M cores: Cortex-M4 and Cortex-M7. The handlers of
 * SVCall and PendSV here replace those of the FreeRTOS port. The rights of the kernel are the privilege of the core, and
 * nPRIV, bit 0 of CONTROL, takes them away.
 *
 * A call, by the stack in use:
 *
 *   gate_enter, svc   stack of the task, without privilege
 *   gate_entered      stack of the task, with privilege, interrupts masked by the SVC handler up to the change of the stack
 *   x_kernel()        gate stack, with privilege
 *   exit              gate stack, then stack of the task, with privilege up to `msr control`
 *
 * At each task switch, a task with a gate has privilege only if its stack pointer is in its gate stack. Nothing about the
 * privilege is stored, so nothing can be changed.
 *
 * In the last instructions of the exit, the task has privilege on a stack that its stage can write to. A task switch
 * there takes the privilege away, by the same rule. The rest of the exit works without it: the core ignores the write to
 * CONTROL (DDI 0403E.e, B1.4.4, page B1-520), and no instruction there uses kernel memory.
 *
 * On a chip with a RAM for code, the code runs from there: in the flash, its time depends on its address.
 */

#include "integration/gate.h"

#include "integration/fast_code.h"
#include "integration/rtos.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define GATE_STACK_WORDS 192

/*
 * Free bytes below the stack pointer of a caller, which the SVC handler checks: an interrupt in the exit stores 104 bytes
 * with floating point and 4 for the alignment with privilege, and the task switch 100 more. The frame of the SVC itself,
 * 32 bytes, is there already.
 */
#define GATE_CALL_FREE (104 + 4 + 100 - 32)
/* Free bytes that the task switch needs: s16 to s31, r4 to r11 and the return code */
#define GATE_SAVE_FREE 100

/* The pointer of a task to its gate, in its control block */
#define GATE_OF_TASK offsetof(StaticTask_t, pvDummy15)

/* An address is inside if `address - base < size`, one comparison without a sign */
typedef struct gate_range_s {
    uint32_t base;
    uint32_t size;
} gate_range_t;

struct gate_s {
    /* Of the caller, valid in a call only */
    uint32_t caller_sp;
    uint32_t caller_lr;
    uint32_t stack_top;
    /* Of the call, from the SVC handler for gate_enter() */
    gate_function_t function;
    /* Where the stack pointer of a caller may be */
    gate_range_t call;
    /* The gate stack: with privilege */
    gate_range_t own;
    /* Where the stack pointer may be at a task switch outside of the gate stack */
    gate_range_t save;
    uint32_t stack[GATE_STACK_WORDS] __attribute__((aligned(8)));
};

/* The table of gate_enable(). Empty while the protection is off */
typedef struct gate_table_s {
    const gate_function_t *functions;
    uint32_t count;
} gate_table_t;
__attribute__((used)) static gate_table_t gate_table;

/* The handler returns the gate in r12. The labels are for the handler and for the test of the gates */
FAST_CODE __attribute__((naked)) __attribute__((aligned(32))) uint64_t gate_enter(
    uintptr_t arg0,
    uintptr_t arg1,
    uintptr_t arg2,
    uintptr_t arg3,
    uint32_t number)
{
    __asm volatile("    ldr r12, [sp]                        \n" /* number */
                   "    svc #1                               \n"
                   ".global gate_entered                     \n"
                   "gate_entered:                            \n"
                   "    str lr, [r12, %[caller_lr]]          \n"
                   "    mov lr, sp                           \n"
                   "    str lr, [r12, %[caller_sp]]          \n"
                   "    ldr lr, [r12, %[stack_top]]          \n"
                   "    mov sp, lr                           \n"
                   "    cpsie i                              \n"
                   "    push {r12, lr}                       \n"
                   "    ldr lr, [r12, %[function]]           \n"
                   "    blx lr                               \n"
                   /* Its result is in r0 and r1 */
                   "    pop {r12, lr}                        \n"
                   "    mrs r3, control                      \n"
                   "    orr r3, r3, #1                       \n"
                   "    ldr lr, [r12, %[caller_lr]]          \n"
                   "    ldr r2, [r12, %[caller_sp]]          \n"
                   /* From here on no access to kernel memory: a task switch takes the privilege away */
                   "    mov sp, r2                           \n"
                   "    msr control, r3                      \n"
                   "    isb                                  \n"
                   "    bx lr                                \n"
                   ".global gate_end                         \n"
                   "gate_end:                                \n"
                   :
                   : [caller_sp] "i"(offsetof(gate_t, caller_sp)),
                     [caller_lr] "i"(offsetof(gate_t, caller_lr)),
                     [stack_top] "i"(offsetof(gate_t, stack_top)),
                     [function] "i"(offsetof(gate_t, function)));
}

/* Declared for the vector table only */
void SVC_Handler(void);
void PendSV_Handler(void);

FAST_CODE __attribute__((naked)) __attribute__((aligned(32))) void SVC_Handler(
    void)
{
    __asm volatile("    tst lr, #4                           \n"
                   "    beq 2f                               \n"
                   "    mrs r0, psp                          \n"
                   "    movw r2, #:lower16:pxCurrentTCB      \n"
                   "    movt r2, #:upper16:pxCurrentTCB      \n"
                   "    ldr r2, [r2]                         \n"
                   "    ldr r2, [r2, %[gate]]                \n"
                   "    cbz r2, 1f                           \n"
                   /*
                    * The stack pointer, before the frame is read. When the core cannot store the frame, a Cortex-M7 takes
                    * MemManage first, but the architecture also allows this handler first: both have the same priority
                    * (B1.5.11, page B1-548)
                    */
                   "    ldrd r1, r3, [r2, %[call]]           \n"
                   "    sub r1, r0, r1                       \n"
                   "    cmp r1, r3                           \n"
                   "    bhs 1f                               \n"
                   /* Without privilege, and from the svc of gate_enter() */
                   "    mrs r1, control                      \n"
                   "    lsls r3, r1, #31                     \n"
                   "    beq 1f                               \n"
                   "    ldr r1, [r0, #24]                    \n" /* pc */
                   "    movw r3, #:lower16:gate_entered      \n"
                   "    movt r3, #:upper16:gate_entered      \n"
                   "    cmp r1, r3                           \n"
                   "    bne 1f                               \n"
                   /* A number with a function */
                   "    ldr r3, [r0, #16]                    \n" /* r12 */
                   "    movw r12, #:lower16:gate_table       \n"
                   "    movt r12, #:upper16:gate_table       \n"
                   "    ldr r1, [r12, %[count]]              \n"
                   "    cmp r3, r1                           \n"
                   "    bhs 1f                               \n"
                   "    ldr r1, [r12, %[functions]]          \n"
                   "    ldr r1, [r1, r3, lsl #2]             \n"
                   "    cbz r1, 1f                           \n"
                   "    str r1, [r2, %[function]]            \n"
                   "    str r2, [r0, #16]                    \n"
                   "    cpsid i                              \n"
                   "    mrs r1, control                      \n"
                   "    bic r1, r1, #1                       \n"
                   "    msr control, r1                      \n"
                   "    bx lr                                \n"
                   "1:  bkpt 255                             \n"
                   "    b 1b                                 \n"
                   /* The start of the first task, once, from Thread mode on the main stack */
                   "2:  cmn lr, #7                           \n"
                   "    bne 1b                               \n"
                   "    b.w vPortSVCHandler                  \n"
                   :
                   : [gate] "i"(GATE_OF_TASK),
                     [call] "i"(offsetof(gate_t, call)),
                     [function] "i"(offsetof(gate_t, function)),
                     [functions] "i"(offsetof(gate_table_t, functions)),
                     [count] "i"(offsetof(gate_table_t, count)));
}

/* As the handler of the port, with the checks and the rule for a task with a gate */
FAST_CODE __attribute__((naked)) __attribute__((aligned(32))) void PendSV_Handler(
    void)
{
    __asm volatile("    mrs r0, psp                          \n"
                   "    isb                                  \n"
                   "    movw r3, #:lower16:pxCurrentTCB      \n"
                   "    movt r3, #:upper16:pxCurrentTCB      \n"
                   "    ldr r2, [r3]                         \n"
                   "    ldr r1, [r2, %[gate]]                \n"
                   "    cbz r1, 1f                           \n"
                   "    ldrd r12, r3, [r1, %[own]]           \n"
                   "    sub r12, r0, r12                     \n"
                   "    cmp r12, r3                          \n"
                   "    blo 1f                               \n"
                   /* Outside of the gate stack, the registers go only to the stack of the task */
                   "    ldrd r12, r3, [r1, %[save]]          \n"
                   "    sub r12, r0, r12                     \n"
                   "    cmp r12, r3                          \n"
                   "    bhs 5f                               \n"
                   "1:  tst r14, #0x10                       \n"
                   "    it eq                                \n"
                   "    vstmdbeq r0!, {s16-s31}              \n"
                   "    stmdb r0!, {r4-r11, r14}             \n"
                   "    str r0, [r2]                         \n"
                   "    mov r0, %[basepri]                   \n"
                   /* The interrupts are off around the write, for erratum 837070 of the Cortex-M7 r0p1 */
                   "    cpsid i                              \n"
                   "    msr basepri, r0                      \n"
                   "    dsb                                  \n"
                   "    isb                                  \n"
                   "    cpsie i                              \n"
                   "    bl vTaskSwitchContext                \n"
                   "    mov r0, #0                           \n"
                   "    msr basepri, r0                      \n"
                   "    movw r3, #:lower16:pxCurrentTCB      \n"
                   "    movt r3, #:upper16:pxCurrentTCB      \n"
                   "    ldr r2, [r3]                         \n"
                   "    ldr r0, [r2]                         \n"
                   "    ldr r1, [r2, %[gate]]                \n"
                   "    mrs r3, control                      \n"
                   "    cbz r1, 4f                           \n"
                   /* The rule: privilege only in the gate stack */
                   "    ldrd r12, r2, [r1, %[own]]           \n"
                   "    sub r12, r0, r12                     \n"
                   "    cmp r12, r2                          \n"
                   "    ite lo                               \n"
                   "    movlo r2, #0                         \n"
                   "    movhs r2, #1                         \n"
                   "    bfi r3, r2, #0, #1                   \n"
                   "    msr control, r3                      \n"
                   "    ldmia r0!, {r4-r11, r14}             \n"
                   /*
                    * The return code comes from a stack that the stage can write to. Bit 4, for floating point, counts.
                    * Bit 1 is always 0, and the core refuses a return with it set. The others say Thread mode and the
                    * stack of a task
                    */
                   "    orn r14, r14, #0x12                  \n"
                   "3:  tst r14, #0x10                       \n"
                   "    it eq                                \n"
                   "    vldmiaeq r0!, {s16-s31}              \n"
                   "    msr psp, r0                          \n"
                   "    isb                                  \n"
                   "    bx r14                               \n"
                   "4:  bic r3, r3, #1                       \n"
                   "    msr control, r3                      \n"
                   "    ldmia r0!, {r4-r11, r14}             \n"
                   "    b 3b                                 \n"
                   "5:  bkpt 255                             \n"
                   "    b 5b                                 \n"
                   :
                   : [gate] "i"(GATE_OF_TASK),
                     [own] "i"(offsetof(gate_t, own)),
                     [save] "i"(offsetof(gate_t, save)),
                     [basepri] "i"(configMAX_SYSCALL_INTERRUPT_PRIORITY));
}

int gate_enable(
    const gate_function_t *functions,
    uint32_t count)
{
    gate_table = (gate_table_t) {.functions = functions, .count = count};
    return 0;
}

int gate_create(
    gate_t **gate,
    const StackType_t *stack,
    uint16_t stack_words)
{
    const uint32_t base = (uint32_t) stack;
    const uint32_t size = stack_words * sizeof(StackType_t);
    gate_t *memory;

    *gate = NULL;
    if (gate_table.count == 0) {
        return 0;
    }
    if (rtos_alloc_fast((void **) &memory, sizeof(*memory)) < 0) {
        return -1;
    }

    /* As the kernel fills the stack of a task: shows its deepest use */
    memset(memory->stack, 0xa5, sizeof(memory->stack));
    memory->stack_top = (uint32_t) &memory->stack[GATE_STACK_WORDS];
    memory->call = (gate_range_t) {.base = base + GATE_CALL_FREE, .size = size - GATE_CALL_FREE};
    memory->own = (gate_range_t) {.base = (uint32_t) memory->stack, .size = sizeof(memory->stack)};
    memory->save = (gate_range_t) {.base = base + GATE_SAVE_FREE, .size = size - GATE_SAVE_FREE};
    *gate = memory;
    return 0;
}

void gate_attach(
    StaticTask_t *tcb,
    gate_t *gate)
{
    vTaskSetThreadLocalStoragePointer((TaskHandle_t) tcb, 0, gate);
}
