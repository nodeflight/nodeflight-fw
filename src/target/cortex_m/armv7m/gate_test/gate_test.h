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
 * The test of the gates: what its files share
 *
 * Two tasks of a stage do the work: the victim, which calls gates, and the attacker, which can preempt it at any
 * instruction and writes to its stack. They run without privilege, so they write only to gate_test_stage_t and the timer.
 * The main task, with privilege, gives them jobs, and prints the results.
 *
 * Each case that ends in a fault takes a start of its own. The number of the next case is in a register that the restart
 * keeps, and the result in RAM that no start clears.
 */

#pragma once

#include "gate_test_port.h"

#include "integration/gate.h"
#include "integration/rtos.h"

#include <stdbool.h>
#include <stdint.h>

#define GATE_TEST_VICTIM_WORDS 512
#define GATE_TEST_TASK_WORDS   256
#define GATE_TEST_BELOW_WORDS  64

/* Words of the code of the gate as a bit field, one bit for each halfword */
#define GATE_TEST_BIT_WORDS 4

/* Calls for one value of the line `cycles` */
#define GATE_TEST_CYCLES_CALLS 100

/* Words of the largest copy of the line `copies` */
#define GATE_TEST_COPY_WORDS 19

/* Bit 9 of a stored xPSR: the core has left out a word to align the stack (DDI 0403E.e, B1.5.7) */
#define GATE_TEST_XPSR_PADDED (UINT32_C(1) << 9)

/* The start of a gate, as gate_s in gate.c */
typedef struct gate_test_gate_s {
    uint32_t caller_sp;
    uint32_t caller_lr;
    uint32_t stack_top;
    uint32_t body;
    uint32_t call_base;
    uint32_t call_size;
    uint32_t gate_base;
    uint32_t gate_size;
} gate_test_gate_t;

/* All that the tasks without privilege write to. gate_test_stage.c knows the offset of call_sp and call_result */
typedef struct gate_test_stage_s {
    uint32_t call_sp;
    uint32_t call_result[2];
    /* The probe: runs at the place that the attacker has chosen for the victim */
    volatile uint32_t probes;
    volatile uint32_t probes_privileged;
    volatile uint32_t probes_wrote;
    /* Calls of the victim that came back, and those with a wrong register, stack pointer or result */
    volatile uint32_t calls;
    volatile uint32_t calls_wrong;
    volatile uint32_t attacks;
    /* The attacker found the victim in its gate stack, where it cannot write */
    volatile uint32_t attacks_in_gate;
    /* Tasks of the stage that had privilege after a wait */
    volatile uint32_t waits_wrong;
    volatile uint32_t helper_control;
    volatile uint32_t helper_runs;
    volatile uint32_t cycles_gate;
    volatile uint32_t cycles_direct;
    /* What the line `copies` copies: the widths of a motor frame are the most */
    uint32_t copied[GATE_TEST_COPY_WORDS];
    /* A gate that the stage has made itself, with its stack */
    gate_test_gate_t fake_gate;
    uint32_t fake_stack[GATE_TEST_BELOW_WORDS] __attribute__((aligned(8)));
    /* Below the stack of the victim, writable for it: shows a write there that the MPU does not stop */
    uint32_t below[GATE_TEST_BELOW_WORDS] __attribute__((aligned(8)));
    uint32_t victim_stack[GATE_TEST_VICTIM_WORDS];
    uint32_t attacker_stack[GATE_TEST_TASK_WORDS];
    uint32_t helper_stack[GATE_TEST_TASK_WORDS];
} gate_test_stage_t;

#define GATE_TEST_STAGE_SIZE 8192
_Static_assert(
    sizeof(gate_test_stage_t) <= GATE_TEST_STAGE_SIZE,
    "size of the memory region");

/* The calls of the test, behind those of the firmware (gate_test_calls.c) */
enum {
    GATE_TEST_TASK_VICTIM = GATE_COUNT,
    GATE_TEST_TASK_ATTACKER,
    GATE_TEST_TASK_SLEEP,
    GATE_TEST_TASK_WAIT,
    GATE_TEST_TASK_SWITCH,
    GATE_TEST_TASK_NESTED,
    GATE_TEST_SWEEP_SUM,
    GATE_TEST_SWEEP_SUM_FP,
    GATE_TEST_SWEEP_COPY,
    GATE_TEST_COUNT
};
extern const gate_function_t gate_test_functions[GATE_TEST_COUNT];

typedef enum gate_test_job_e {
    GATE_TEST_JOB_NONE,
    /* A call for each delay of the interrupt */
    GATE_TEST_JOB_SWEEP,
    GATE_TEST_JOB_WAITS,
    GATE_TEST_JOB_CYCLES,
    GATE_TEST_JOB_SWITCHES,
    /* A case of gate_test_case.c */
    GATE_TEST_JOB_CASE
} gate_test_job_t;

/* What the interrupt of the timer does */
typedef enum gate_test_irq_e {
    /* Nothing else than to take the place */
    GATE_TEST_IRQ_NOTE,
    /* Wakes the attacker, for a task switch and back */
    GATE_TEST_IRQ_SWITCH,
    /* The same, and the attacker sends the victim to the probe */
    GATE_TEST_IRQ_ATTACK,
    /* Calls a gate, which no interrupt may do */
    GATE_TEST_IRQ_CALL
} gate_test_irq_t;

/* gate_test.c: kernel memory, which the stage can read */
extern gate_test_stage_t *gate_test_stage;
/* The probe writes to it: only code with privilege can */
extern volatile uint32_t gate_test_kernel_word;

/* gate_test_log.c */
/** Writes one line, and waits until it is sent. Feeds the watchdog */
__attribute__((format(
    printf,
    1,
    2))) void
gate_test_log_println(
    const char *fmt,
    ...);

/* gate_test_fault.c */
typedef enum gate_test_outcome_e {
    /* The case has not ended: a reset by the watchdog, or by hand */
    GATE_TEST_OUTCOME_NONE,
    GATE_TEST_OUTCOME_FAULT,
    /* The code went on after the place where the fault belongs */
    GATE_TEST_OUTCOME_CONTINUED
} gate_test_outcome_t;

typedef struct gate_test_result_s {
    /* Tells a result from what the RAM holds after power-on */
    uint32_t valid;
    uint32_t number;
    volatile gate_test_outcome_t outcome;
    /* Of the first fault, or 0 */
    uint32_t exception;
    uint32_t exc_return;
    uint32_t cfsr;
    uint32_t hfsr;
    uint32_t mmfar;
    /* 0 if the core could not store the frame */
    uint32_t pc;
    /* CONTROL in the handler of the fault that the firmware runs for its modules */
    uint32_t handler_control;
    uint32_t probes;
    uint32_t probes_privileged;
    /* Words that have changed around the pointer of the case */
    uint32_t changed;
} gate_test_result_t;

/** Takes the vector table into RAM, and registers the handler of the faults */
void gate_test_fault_init(gate_test_result_t *result);
void gate_test_fault_set_vector(
    uint32_t number,
    void (*handler)(void));
/** Takes a copy of the memory. The words from skip on, skip_words of them, may change: the core stores its frame there */
void gate_test_fault_watch(
    const uint32_t *start,
    uint32_t words,
    const uint32_t *skip,
    uint32_t skip_words);
/** Ends a case, and restarts the device */
__attribute__((noreturn)) void gate_test_fault_end(gate_test_outcome_t outcome);

/* gate_test_case.c */
uint32_t gate_test_case_get_count(void);
/** Runs a case, from 1 to the count. Does not return */
__attribute__((noreturn)) void gate_test_case_run(uint32_t number);
void gate_test_case_print(
    uint32_t number,
    const gate_test_result_t *result);
/* The parts of the case that the tasks of the stage run */
void gate_test_case_victim(void);
void gate_test_case_attacker(void);

/* gate_test_stage.c: without privilege */
void gate_test_stage_victim(void *storage);
void gate_test_stage_attacker(void *storage);
void gate_test_stage_helper(void *storage);
/** Starts the victim again, on an empty stack */
__attribute__((noreturn)) void gate_test_stage_restart(void);
/** The probe: notes if it has privilege, and writes to gate_test_kernel_word. A fault is expected there */
__attribute__((noreturn)) void gate_test_stage_probe(void);

extern volatile uint32_t gate_test_stage_skip;

/** Sends a task to the probe, by the registers that its task switch has stored. Returns the frame of the exception */
uint32_t *gate_test_stage_redirect(uint32_t *saved);

/* gate_test_switch.c: a task switch that saves the privilege of each task instead of the rule, to see the test fail */
void gate_test_switch_saved(void);
/** Before a change to gate_test_switch_saved(), with all tasks of the stage in a gate */
void gate_test_switch_reset(void);

/* gate_test_sweep.c */
typedef struct gate_test_sweep_s {
    volatile uint32_t steps;
    volatile gate_test_irq_t irq;
    volatile bool caller_fp;
    volatile bool body_fp;
    /* Interrupts of the timer */
    volatile uint32_t irqs;
    /* Those that found another task or an interrupt */
    volatile uint32_t irqs_other;
    volatile uint32_t irqs_fp;
    volatile uint32_t faults;
    volatile uint32_t delay_min;
    volatile uint32_t delay_max;
    volatile uint32_t hits[GATE_TEST_BIT_WORDS];
    /* As hits, with privilege on the stack of the task */
    volatile uint32_t window[GATE_TEST_BIT_WORDS];
} gate_test_sweep_t;
extern gate_test_sweep_t gate_test_sweep;

void gate_test_sweep_init(void);
void gate_test_sweep_run(void);
void gate_test_sweep_print_cycles(void);
/** The call that measures copies with the buffer of the stage, with the rights of the task and without them */
void gate_test_sweep_copy(uint32_t *buffer);
void gate_test_sweep_copy_kernel(uint32_t *buffer);
/* The calls: the same value, without and with the use of all floating point registers */
uint64_t gate_test_sweep_sum(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d);
uint64_t gate_test_sweep_sum_fp(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d);
/* The first one is also for the time without a gate */
uint64_t gate_test_sweep_sum_kernel(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d);
uint64_t gate_test_sweep_sum_fp_kernel(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d);

/* gate_test_task.c */
void gate_test_task_init(void);
/** Gives a job to the victim, and waits for its end */
void gate_test_task_run(gate_test_job_t job);
/** Tasks of both kinds at their first instruction, and waits in a gate with other tasks in between */
void gate_test_task_run_waits(void);
void gate_test_task_run_switches(void);
bool gate_test_task_is_victim(void);
void gate_test_task_wake_attacker_from_isr(void);
/** Returns the registers that the last task switch has stored for the victim */
uint32_t *gate_test_task_get_victim_frame(void);
const gate_test_gate_t *gate_test_task_get_victim_gate(void);
/* The calls */
gate_test_job_t gate_test_task_victim(void);
gate_test_job_t gate_test_task_victim_kernel(void);
gate_test_job_t gate_test_task_attacker(void);
gate_test_job_t gate_test_task_attacker_kernel(void);
void gate_test_task_sleep(void);
void gate_test_task_sleep_kernel(void);
void gate_test_task_wait(bool event);
void gate_test_task_wait_kernel(bool event);
void gate_test_task_switch(bool leader);
void gate_test_task_switch_kernel(bool leader);
void gate_test_task_nested(void);
void gate_test_task_nested_kernel(void);

/* gate.c: labels in the code of the gate, without the bit for Thumb */
extern const uint16_t gate_entered[];
extern const uint16_t gate_end[];

/** Returns the address of the first instruction of a function, without the bit for Thumb */
static inline uint32_t gate_test_code_address(
    uintptr_t code)
{
    return code & ~UINT32_C(1);
}
