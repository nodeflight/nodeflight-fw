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
 * The faults of the test. The vectors of HardFault and MemManage note the registers of the fault, then go to the handlers
 * of the firmware (cortex_m/fault_irq.c). Those run gate_test_fault_run() as the handler of a module: this shows that
 * such a handler has privilege, also after a fault of a task without it.
 *
 * The probe of the sweep ends in a fault each time: this one starts the victim again instead.
 */

#include "gate_test.h"

#include "core/fault.h"

#include <string.h>

/* The system exceptions, and the interrupts of the chip */
#define GATE_TEST_FAULT_VECTORS (16 + GATE_TEST_BOARD_IRQS)

#define GATE_TEST_FAULT_WATCH_WORDS 128

/* The write of the probe */
#define GATE_TEST_FAULT_CFSR_PROBE (SCB_CFSR_DACCVIOL_Msk | SCB_CFSR_MMARVALID_Msk)

/* VTOR takes a multiple of the size of the table, rounded up to a power of 2 */
_Static_assert(
    GATE_TEST_FAULT_VECTORS <= 128,
    "alignment of the vector table");
static uint32_t gate_test_fault_vectors[GATE_TEST_FAULT_VECTORS] __attribute__((aligned(512)));

static gate_test_result_t *gate_test_fault_result;

static struct {
    const uint32_t *start;
    uint32_t words;
    const uint32_t *skip;
    uint32_t skip_words;
    uint32_t copy[GATE_TEST_FAULT_WATCH_WORDS];
} gate_test_fault_watched;

/* What the core stores at an exception, the part without floating point */
typedef struct gate_test_fault_frame_s {
    uint32_t r[4];
    uint32_t r12;
    uint32_t lr;
    uint32_t pc;
    uint32_t xpsr;
} gate_test_fault_frame_t;

/**
 * Returns true if the exception can return: the probe of the sweep has not reached the memory of the kernel
 */
__attribute__((used)) static bool gate_test_fault_enter(
    gate_test_fault_frame_t *frame,
    uint32_t exc_return)
{
    gate_test_result_t *result = gate_test_fault_result;
    const uint32_t cfsr = SCB->CFSR;
    const bool stored = (cfsr & (SCB_CFSR_MSTKERR_Msk | SCB_CFSR_STKERR_Msk)) == 0;

    if (result->number == 0 && __get_IPSR() == 4 && cfsr == GATE_TEST_FAULT_CFSR_PROBE &&
        SCB->MMFAR == (uint32_t) &gate_test_kernel_word && (exc_return & 4) != 0 && gate_test_task_is_victim()) {
        gate_test_sweep.faults++;
        SCB->CFSR = cfsr;
        frame->pc = gate_test_code_address((uintptr_t) gate_test_stage_restart);
        frame->xpsr = (frame->xpsr & GATE_TEST_XPSR_PADDED) | xPSR_T_Msk;
        return true;
    }

    /* A second fault, in the handlers of the first one */
    if (result->exception != 0) {
        return false;
    }
    result->exception = __get_IPSR();
    result->exc_return = exc_return;
    result->cfsr = cfsr;
    result->hfsr = SCB->HFSR;
    result->mmfar = (cfsr & SCB_CFSR_MMARVALID_Msk) != 0 ? SCB->MMFAR : 0;
    /* After a failed check, the frame is that of the handler with the check, on the main stack */
    result->pc = stored || (exc_return & 4) == 0 ? frame->pc : 0;
    return false;
}

/* The registers and the stacks are those of the exception again when the handler of the firmware starts */
__attribute__((naked)) static void gate_test_fault_vector(
    void)
{
    __asm volatile("tst lr, #4                   \n"
                   "ite eq                       \n"
                   "mrseq r0, msp                \n"
                   "mrsne r0, psp                \n"
                   "mov r1, lr                   \n"
                   "push {r4, lr}                \n"
                   "bl gate_test_fault_enter     \n"
                   "pop {r4, lr}                 \n"
                   "cbz r0, 1f                   \n"
                   "bx lr                        \n"
                   "1:                           \n"
                   "mrs r0, ipsr                 \n"
                   "cmp r0, #4                   \n"
                   "beq.w MemManage_Handler      \n"
                   "b.w HardFault_Handler        \n");
}

void gate_test_fault_end(
    gate_test_outcome_t outcome)
{
    gate_test_result_t *result = gate_test_fault_result;
    const uint32_t *skip = gate_test_fault_watched.skip;
    const uint32_t *word;

    for (uint32_t i = 0; i < gate_test_fault_watched.words; i++) {
        word = &gate_test_fault_watched.start[i];
        if (*word != gate_test_fault_watched.copy[i] &&
            (word < skip || word >= skip + gate_test_fault_watched.skip_words)) {
            result->changed++;
        }
    }
    if (gate_test_stage != NULL) {
        result->probes = gate_test_stage->probes;
        result->probes_privileged = gate_test_stage->probes_privileged;
    }
    /* Last: a fault in the lines above leaves no result */
    result->outcome = outcome;
    __DSB();
    NVIC_SystemReset();
}

static void gate_test_fault_run(
    void *storage)
{
    gate_test_result_t *result = storage;

    result->handler_control = __get_CONTROL();
    gate_test_fault_end(GATE_TEST_OUTCOME_FAULT);
}

void gate_test_fault_init(
    gate_test_result_t *result)
{
    gate_test_fault_result = result;
    if (fault_register_handler(gate_test_fault_run, result) < 0) {
        RTOS_ASSERT(false);
    }

    memcpy(gate_test_fault_vectors, (const void *) SCB->VTOR, sizeof(gate_test_fault_vectors));
    gate_test_fault_set_vector(3, gate_test_fault_vector);
    gate_test_fault_set_vector(4, gate_test_fault_vector);
    SCB->VTOR = (uint32_t) gate_test_fault_vectors;
    __DSB();
    __ISB();
}

void gate_test_fault_set_vector(
    uint32_t number,
    void (*handler)(void))
{
    gate_test_fault_vectors[number] = (uint32_t) handler;
    __DSB();
    __ISB();
}

void gate_test_fault_watch(
    const uint32_t *start,
    uint32_t words,
    const uint32_t *skip,
    uint32_t skip_words)
{
    RTOS_ASSERT(words <= GATE_TEST_FAULT_WATCH_WORDS);
    gate_test_fault_watched.start = start;
    gate_test_fault_watched.words = words;
    gate_test_fault_watched.skip = skip;
    gate_test_fault_watched.skip_words = skip_words;
    for (uint32_t i = 0; i < words; i++) {
        gate_test_fault_watched.copy[i] = start[i];
    }
}
