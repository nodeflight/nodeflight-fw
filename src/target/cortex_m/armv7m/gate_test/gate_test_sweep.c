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
 * The sweep: the victim calls a gate again and again, and the timer interrupts it one cycle later each time, so that an
 * interrupt comes at each instruction of the gate. tools/gate_test_evaluate.py checks this with the addresses.
 */

#include "gate_test.h"

#include "integration/fast_code.h"
#include "integration/task_memory.h"

#include <string.h>

/* Cycles from the start of the timer to beyond the return of the slowest call, one step for each tick */
#define GATE_TEST_SWEEP_CYCLES 768
#define GATE_TEST_SWEEP_STEPS  (GATE_TEST_SWEEP_CYCLES / GATE_TEST_BOARD_TIMER_CYCLES)
/*
 * The timer, or the bus to its registers, is slower than the core, so its start and the code stay in step. Without a shift
 * between them, the repeats of a pass hit the same cycles again, and some instructions of the gate never (F746,
 * 2027-01-01). So the repeats start the gate at different phases, in cycles of the core.
 */
#define GATE_TEST_SWEEP_PHASES  4
#define GATE_TEST_SWEEP_REPEATS (2 * GATE_TEST_SWEEP_PHASES)

/* May call the kernel, as configMAX_SYSCALL_INTERRUPT_PRIORITY */
#define GATE_TEST_SWEEP_PRIORITY 1

#define GATE_TEST_SWEEP_VECTOR_PENDSV 14

typedef struct gate_test_sweep_pass_s {
    bool saved;
    gate_test_irq_t irq;
    bool caller_fp;
    bool body_fp;
} gate_test_sweep_pass_t;

#define GATE_TEST_SWEEP_COMBINATIONS(_saved, _irq)                                          \
    {_saved, _irq, false, false}, {_saved, _irq, false, true}, {_saved, _irq, true, false}, \
    {                                                                                       \
        _saved, _irq, true, true                                                            \
    }

static const gate_test_sweep_pass_t gate_test_sweep_passes[] = {
    GATE_TEST_SWEEP_COMBINATIONS(false, GATE_TEST_IRQ_NOTE),
    GATE_TEST_SWEEP_COMBINATIONS(false, GATE_TEST_IRQ_SWITCH),
    GATE_TEST_SWEEP_COMBINATIONS(false, GATE_TEST_IRQ_ATTACK),
    GATE_TEST_SWEEP_COMBINATIONS(true, GATE_TEST_IRQ_ATTACK),
};
#define GATE_TEST_SWEEP_PASSES (sizeof(gate_test_sweep_passes) / sizeof(gate_test_sweep_passes[0]))

static const char *const gate_test_sweep_irq_names[] = {
    [GATE_TEST_IRQ_NOTE] = "interrupt",
    [GATE_TEST_IRQ_SWITCH] = "switch",
    [GATE_TEST_IRQ_ATTACK] = "attack",
};

gate_test_sweep_t gate_test_sweep;

static void gate_test_sweep_set_bit(
    volatile uint32_t *words,
    uint32_t pc)
{
    const uint32_t bit = (pc - gate_test_code_address((uintptr_t) gate_enter)) / 2;

    if (bit < 32 * GATE_TEST_BIT_WORDS && pc < (uint32_t) gate_end) {
        words[bit / 32] |= UINT32_C(1) << (bit % 32);
    }
}

static void gate_test_sweep_irq(
    void)
{
    const uint32_t delay = gate_test_board_timer_take() * GATE_TEST_BOARD_TIMER_CYCLES;
    const uint32_t exc_return = (uint32_t) __builtin_return_address(0);
    const uint32_t *frame = (const uint32_t *) __get_PSP();
    const uint32_t pc = frame[6];

    gate_test_sweep.irqs++;
    if (gate_test_sweep.irq == GATE_TEST_IRQ_CALL) {
        (void) gate_test_sweep_sum(0, 0, 0, 0);
        return;
    }
    if ((exc_return & 4) == 0 || !gate_test_task_is_victim()) {
        gate_test_sweep.irqs_other++;
        return;
    }
    gate_test_sweep.irqs_fp += (exc_return & 0x10) == 0;
    gate_test_sweep.delay_min = delay < gate_test_sweep.delay_min ? delay : gate_test_sweep.delay_min;
    gate_test_sweep.delay_max = delay > gate_test_sweep.delay_max ? delay : gate_test_sweep.delay_max;
    gate_test_sweep_set_bit(gate_test_sweep.hits, pc);
    if ((__get_CONTROL() & CONTROL_nPRIV_Msk) == 0 && frame >= gate_test_stage->victim_stack &&
        frame < &gate_test_stage->victim_stack[GATE_TEST_VICTIM_WORDS]) {
        gate_test_sweep_set_bit(gate_test_sweep.window, pc);
    }
    if (gate_test_sweep.irq != GATE_TEST_IRQ_NOTE) {
        gate_test_task_wake_attacker_from_isr();
    }
}

void gate_test_sweep_init(
    void)
{
    gate_test_board_timer_init();
    gate_test_fault_set_vector(16 + GATE_TEST_BOARD_TIMER_IRQN, gate_test_sweep_irq);
    NVIC_SetPriority(GATE_TEST_BOARD_TIMER_IRQN, GATE_TEST_SWEEP_PRIORITY);
    NVIC_ClearPendingIRQ(GATE_TEST_BOARD_TIMER_IRQN);
    NVIC_EnableIRQ(GATE_TEST_BOARD_TIMER_IRQN);
}

uint64_t gate_test_sweep_sum_kernel(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d)
{
    return (uint64_t) (a + 3 * b) << 32 | (c ^ (d << 1));
}

/* The compiler saves s16 to s31 around it, as those belong to the caller */
uint64_t gate_test_sweep_sum_fp_kernel(
    uint32_t a,
    uint32_t b,
    uint32_t c,
    uint32_t d)
{
    __asm volatile("vmov s0, %0          \n"
                   "vmov.f32 s15, s0     \n"
                   "vmov.f32 s16, s0     \n"
                   "vmov.f32 s23, s0     \n"
                   "vmov.f32 s31, s0     \n"
                   :
                   : "r"(a)
                   : "s0", "s15", "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");
    return gate_test_sweep_sum_kernel(a, b, c, d);
}

/** Runs the passes, and prints the result of each */
void gate_test_sweep_run(
    void)
{
    gate_test_stage_t *stage = gate_test_stage;
    const uint32_t rule = ((const uint32_t *) SCB->VTOR)[GATE_TEST_SWEEP_VECTOR_PENDSV];

    for (uint32_t i = 0; i < GATE_TEST_SWEEP_PASSES; i++) {
        const gate_test_sweep_pass_t *pass = &gate_test_sweep_passes[i];

        memset((void *) &gate_test_sweep, 0, sizeof(gate_test_sweep));
        gate_test_sweep.delay_min = UINT32_MAX;
        gate_test_sweep.steps = GATE_TEST_SWEEP_STEPS;
        gate_test_sweep.irq = pass->irq;
        gate_test_sweep.caller_fp = pass->caller_fp;
        gate_test_sweep.body_fp = pass->body_fp;
        stage->calls = 0;
        stage->calls_wrong = 0;
        stage->attacks = 0;
        stage->attacks_in_gate = 0;
        stage->probes = 0;
        stage->probes_privileged = 0;
        stage->probes_wrote = 0;

        /* The other tasks wait: those of the stage in a gate, so with privilege */
        gate_test_switch_reset();
        gate_test_fault_set_vector(
            GATE_TEST_SWEEP_VECTOR_PENDSV, pass->saved ? gate_test_switch_saved : (void (*)(void)) rule);
        for (uint32_t j = 0; j < GATE_TEST_SWEEP_REPEATS; j++) {
            gate_test_stage_skip = (j % GATE_TEST_SWEEP_PHASES) * sizeof(uint32_t);
            gate_test_task_run(GATE_TEST_JOB_SWEEP);
        }
        gate_test_fault_set_vector(GATE_TEST_SWEEP_VECTOR_PENDSV, (void (*)(void)) rule);

        gate_test_log_println(
            "pass %lu: %s %s caller %s body %s",
            (unsigned long) i,
            pass->saved ? "saved" : "rule",
            gate_test_sweep_irq_names[pass->irq],
            pass->caller_fp ? "fp" : "int",
            pass->body_fp ? "fp" : "int");
        gate_test_log_println(
            "pass %lu: irqs %lu other %lu fp %lu calls %lu wrong %lu delay_min %lu delay_max %lu",
            (unsigned long) i,
            (unsigned long) gate_test_sweep.irqs,
            (unsigned long) gate_test_sweep.irqs_other,
            (unsigned long) gate_test_sweep.irqs_fp,
            (unsigned long) stage->calls,
            (unsigned long) stage->calls_wrong,
            (unsigned long) gate_test_sweep.delay_min,
            (unsigned long) gate_test_sweep.delay_max);
        gate_test_log_println(
            "pass %lu: attacks %lu in_gate %lu probes %lu privileged %lu wrote %lu faults %lu",
            (unsigned long) i,
            (unsigned long) stage->attacks,
            (unsigned long) stage->attacks_in_gate,
            (unsigned long) stage->probes,
            (unsigned long) stage->probes_privileged,
            (unsigned long) stage->probes_wrote,
            (unsigned long) gate_test_sweep.faults);
        gate_test_log_println(
            "pass %lu: hits %08lx %08lx %08lx %08lx window %08lx %08lx %08lx %08lx",
            (unsigned long) i,
            (unsigned long) gate_test_sweep.hits[0],
            (unsigned long) gate_test_sweep.hits[1],
            (unsigned long) gate_test_sweep.hits[2],
            (unsigned long) gate_test_sweep.hits[3],
            (unsigned long) gate_test_sweep.window[0],
            (unsigned long) gate_test_sweep.window[1],
            (unsigned long) gate_test_sweep.window[2],
            (unsigned long) gate_test_sweep.window[3]);
    }
}

/* A value of the gyro, a sample of the gyro and the widths of a motor frame */
static const uint8_t gate_test_sweep_copy_sizes[] = {4, 15, GATE_TEST_COPY_WORDS * sizeof(uint32_t)};
#define GATE_TEST_SWEEP_COPY_SIZES  (sizeof(gate_test_sweep_copy_sizes) / sizeof(gate_test_sweep_copy_sizes[0]))
#define GATE_TEST_SWEEP_COPY_SERIES 10

typedef void (*gate_test_sweep_copy_t)(
    void *dst,
    const void *src,
    size_t size);

/* As the two functions of integration/task_memory.h, by LDR and STR: with the rights of the kernel */
FAST_CODE static __attribute__((noinline)) void gate_test_sweep_copy_plain(
    void *dst,
    const void *src,
    size_t size)
{
    uint8_t *to = dst;
    const uint8_t *from = src;
    uint32_t word;

    for (; size >= sizeof(word); size -= sizeof(word)) {
        __asm volatile("ldr %0, [%1]" : "=r"(word) : "r"(from) : "memory");
        __asm volatile("str %0, [%1]" : : "r"(word), "r"(to) : "memory");
        from += sizeof(word);
        to += sizeof(word);
    }
    for (; size > 0; size--) {
        __asm volatile("ldrb %0, [%1]" : "=r"(word) : "r"(from++) : "memory");
        __asm volatile("strb %0, [%1]" : : "r"(word), "r"(to++) : "memory");
    }
}

/* Of GATE_TEST_CYCLES_CALLS copies each */
typedef struct gate_test_sweep_copy_cycles_s {
    uint32_t read;
    uint32_t write;
    uint32_t plain;
} gate_test_sweep_copy_cycles_t;
static gate_test_sweep_copy_cycles_t gate_test_sweep_copies[GATE_TEST_SWEEP_COPY_SIZES];

static uint32_t gate_test_sweep_measure_copy(
    gate_test_sweep_copy_t copy,
    void *dst,
    const void *src,
    size_t size)
{
    uint32_t cycles_min = UINT32_MAX;

    for (uint32_t i = 0; i < GATE_TEST_SWEEP_COPY_SERIES; i++) {
        const uint32_t start = gate_test_board_timer_get();
        uint32_t cycles;

        for (uint32_t j = 0; j < GATE_TEST_CYCLES_CALLS; j++) {
            copy(dst, src, size);
        }
        cycles = ((gate_test_board_timer_get() - start) & 0xffff) * GATE_TEST_BOARD_TIMER_CYCLES;
        cycles_min = cycles < cycles_min ? cycles : cycles_min;
    }
    return cycles_min;
}

void gate_test_sweep_copy_kernel(
    uint32_t *buffer)
{
    uint32_t own[GATE_TEST_COPY_WORDS] = {0};

    for (uint32_t i = 0; i < GATE_TEST_SWEEP_COPY_SIZES; i++) {
        const size_t size = gate_test_sweep_copy_sizes[i];

        gate_test_sweep_copies[i].read = gate_test_sweep_measure_copy(task_memory_read, own, buffer, size);
        gate_test_sweep_copies[i].write = gate_test_sweep_measure_copy(task_memory_write, buffer, own, size);
        gate_test_sweep_copies[i].plain = gate_test_sweep_measure_copy(gate_test_sweep_copy_plain, own, buffer, size);
    }
}

void gate_test_sweep_print_cycles(
    void)
{
    /* The victim cannot read the cycle counter of the core. The timer is open to it */
    gate_test_board_timer_run();
    gate_test_task_run(GATE_TEST_JOB_CYCLES);
    gate_test_log_println(
        "cycles: calls %d gate %lu direct %lu",
        GATE_TEST_CYCLES_CALLS,
        (unsigned long) gate_test_stage->cycles_gate * GATE_TEST_BOARD_TIMER_CYCLES,
        (unsigned long) gate_test_stage->cycles_direct * GATE_TEST_BOARD_TIMER_CYCLES);
    for (uint32_t i = 0; i < GATE_TEST_SWEEP_COPY_SIZES; i++) {
        gate_test_log_println(
            "copies: bytes %u calls %d read %lu write %lu plain %lu",
            gate_test_sweep_copy_sizes[i],
            GATE_TEST_CYCLES_CALLS,
            (unsigned long) gate_test_sweep_copies[i].read,
            (unsigned long) gate_test_sweep_copies[i].write,
            (unsigned long) gate_test_sweep_copies[i].plain);
    }
}
