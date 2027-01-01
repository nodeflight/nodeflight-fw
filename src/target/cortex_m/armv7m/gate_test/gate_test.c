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
 * The start of the test, and the order of its parts: the first start runs all that needs no fault, and each further one
 * a case of gate_test_case.c. The restarts are in this program only: the firmware halts at a fault.
 *
 * The number of the next part is in a register that a software reset keeps. It moves on before the part runs, so each part
 * runs at most once and the series ends, whatever a part does. On a chip that loses the number at a reset by the
 * watchdog, the series stops there.
 */

#include "gate_test.h"

#include "core/identity.h"
#include "core/platform.h"

#include "integration/heap.h"
#include "integration/stage.h"

#include "systime.h"

/* The number in the lower byte, and the start of the build ID above it: another image starts from the beginning */
#define GATE_TEST_NEXT_NUMBER 0xff

#define GATE_TEST_RESULT_VALID UINT32_C(0x9a7e7e57)

/* Before the first start of the watchdog: on the nRF52840 only a reset by the pin stops it, and the debugger needs the time
 * after that to halt the core for a write of the flash */
#define GATE_TEST_START_MS 5000

gate_test_stage_t *gate_test_stage;
volatile uint32_t gate_test_kernel_word;

/* The first block of the heap, so it has the same address at each start, and nothing clears it */
static gate_test_result_t *gate_test_result;

static uint16_t gate_test_get_marker(
    void)
{
    const uint8_t *id = NULL;

    RTOS_ASSERT(identity_get_build_id(&id) >= 1);
    return (uint16_t) (id[0] << 8);
}

/** Returns the number of the part to run, or 0 for a new series: after any reset that is not of the test itself */
static uint32_t gate_test_get_next(
    void)
{
    const platform_reset_cause_t cause = platform_get_reset_cause();
    const uint16_t value = gate_test_board_get_kept();

    if ((cause != PLATFORM_RESET_SOFTWARE && cause != PLATFORM_RESET_WATCHDOG) ||
        (value & ~GATE_TEST_NEXT_NUMBER) != gate_test_get_marker()) {
        return 0;
    }
    return value & GATE_TEST_NEXT_NUMBER;
}

static void gate_test_create_stage(
    void)
{
    uint8_t *memory = NULL;

    /* A region starts at a multiple of its size */
    if (stage_begin() < 0 || rtos_alloc_stage((void **) &memory, 2 * GATE_TEST_STAGE_SIZE) < 0) {
        RTOS_ASSERT(false);
    }
    gate_test_stage = (gate_test_stage_t *) (((uint32_t) memory + GATE_TEST_STAGE_SIZE - 1) &
                                             ~(uint32_t) (GATE_TEST_STAGE_SIZE - 1));
}

static void gate_test_print_start(
    void)
{
    const uint8_t *id = NULL;
    char text[2 * 20 + 1] = "";
    static const char digits[] = "0123456789abcdef";
    const uint8_t size = identity_get_build_id(&id);

    for (uint8_t i = 0; i < size && i < 20; i++) {
        text[2 * i] = digits[id[i] >> 4];
        text[2 * i + 1] = digits[id[i] & 0xf];
        text[2 * i + 2] = '\0';
    }
    gate_test_log_println(
        "begin: build %s core %lx cases %lu clock %lu",
        text,
        (unsigned long) ((SCB->CPUID & SCB_CPUID_PARTNO_Msk) >> SCB_CPUID_PARTNO_Pos),
        (unsigned long) gate_test_case_get_count(),
        (unsigned long) SystemCoreClock);
}

/** Keeps the device from a restart by the watchdog, after the end of the series */
__attribute__((noreturn)) static void gate_test_stop(
    void)
{
    gate_test_board_set_kept(0);
    for (;;) {
        gate_test_board_feed_watchdog();
        rtos_delay(rtos_ms_to_ticks(100));
    }
}

static void gate_test_task(
    void *storage)
{
    const uint32_t count = gate_test_case_get_count();
    const uint32_t number = gate_test_get_next();
    const uint16_t next = (uint16_t) (gate_test_get_marker() | (number + 1));

    (void) storage;
    gate_test_board_init();
    /* A debugger halts the core at the breakpoint of a failed check, and can halt it at a restart */
    if ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0) {
        gate_test_log_println("stop: [debug error]: Debugger connected");
        gate_test_stop();
    }

    if (number == 0 && platform_get_reset_cause() == PLATFORM_RESET_WATCHDOG) {
        gate_test_log_println("stop: [watchdog error]: Lost number of next case");
        gate_test_stop();
    }

    if (number == 0) {
        rtos_delay(rtos_ms_to_ticks(GATE_TEST_START_MS));
    }
    gate_test_board_start_watchdog();

    if (number == 0) {
        gate_test_print_start();
    } else {
        const bool valid = gate_test_result->valid == GATE_TEST_RESULT_VALID && gate_test_result->number == number - 1;

        if (!valid) {
            *gate_test_result = (gate_test_result_t) {.outcome = GATE_TEST_OUTCOME_NONE};
        }
        gate_test_case_print(number - 1, gate_test_result);
    }
    if (number > count) {
        gate_test_log_println("end: cases %lu", (unsigned long) count);
        gate_test_stop();
    }

    *gate_test_result = (gate_test_result_t) {.valid = GATE_TEST_RESULT_VALID, .number = number};
    gate_test_board_set_kept(next);
    if (gate_test_board_get_kept() != next) {
        gate_test_log_println("stop: [record error]: Cannot keep number of next case");
        gate_test_stop();
    }

    gate_test_fault_init(gate_test_result);
    gate_test_create_stage();
    gate_test_board_set_regions(gate_test_stage, GATE_TEST_STAGE_SIZE);
    if (gate_enable(gate_test_functions, GATE_TEST_COUNT) < 0) {
        RTOS_ASSERT(false);
    }
    gate_test_sweep_init();
    gate_test_task_init();

    if (number > 0) {
        gate_test_case_run(number);
    }
    gate_test_task_run_waits();
    gate_test_sweep_print_cycles();
    gate_test_task_run_switches();
    gate_test_sweep_run();
    gate_test_fault_end(GATE_TEST_OUTCOME_CONTINUED);
}

int main(
    void)
{
    rtos_init();
    gate_test_result = heap_alloc(sizeof(*gate_test_result));
    platform_init();
    systime_init();

    RTOS_TASK_SYSTEM(MAIN, NULL, gate_test_task, NULL);

    rtos_start();
    return 0;
}
