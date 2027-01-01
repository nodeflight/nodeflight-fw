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
 * The nRF52840-DK, see gate_test_port.h. The log is the serial port of the debugger on the board, P0.06. All pages are of
 * the nRF52840 Product Specification v1.7
 */

#include "../gate_test_port.h"

#include <stddef.h>

#define GATE_TEST_BOARD_TX_PIN 6

#define GATE_TEST_BOARD_WDT_SECONDS 4
#define GATE_TEST_BOARD_WDT_CLOCK   32768

/* The regions of the test, beside the one of stack_guard.h */
#define GATE_TEST_BOARD_REGION_RAM   0
#define GATE_TEST_BOARD_REGION_FLASH 1
#define GATE_TEST_BOARD_REGION_TIMER 3
#define GATE_TEST_BOARD_REGION_STAGE 4

#define GATE_TEST_BOARD_RAM 0x20000000

_Static_assert(
    GATE_TEST_BOARD_TIMER_START == NRF_TIMER3_BASE + offsetof(
                                                         NRF_TIMER_Type,
                                                         TASKS_START),
    "start of the timer");

/* A software reset does not stop the watchdog, and its registers are locked while it runs (5.3.6.8, page 73; 6.36.3) */
void gate_test_board_start_watchdog(
    void)
{
    NRF_WDT->CONFIG = (WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos) | (WDT_CONFIG_HALT_Pause << WDT_CONFIG_HALT_Pos);
    NRF_WDT->CRV = GATE_TEST_BOARD_WDT_SECONDS * GATE_TEST_BOARD_WDT_CLOCK - 1;
    NRF_WDT->RREN = WDT_RREN_RR0_Msk;
    NRF_WDT->TASKS_START = 1;
    gate_test_board_feed_watchdog();
}

void gate_test_board_init(
    void)
{
    NRF_P0->OUTSET = 1UL << GATE_TEST_BOARD_TX_PIN;
    NRF_P0->DIRSET = 1UL << GATE_TEST_BOARD_TX_PIN;
    NRF_UART0->PSEL.TXD = GATE_TEST_BOARD_TX_PIN;
    NRF_UART0->BAUDRATE = UART_BAUDRATE_BAUDRATE_Baud1M << UART_BAUDRATE_BAUDRATE_Pos;
    NRF_UART0->ENABLE = UART_ENABLE_ENABLE_Enabled << UART_ENABLE_ENABLE_Pos;
    NRF_UART0->TASKS_STARTTX = 1;
}

void gate_test_board_feed_watchdog(
    void)
{
    NRF_WDT->RR[0] = WDT_RR_RR_Reload;
}

void gate_test_board_log_write(
    char c)
{
    NRF_UART0->EVENTS_TXDRDY = 0;
    NRF_UART0->TXD = (uint8_t) c;
    while (NRF_UART0->EVENTS_TXDRDY == 0) {
    }
}

void gate_test_board_log_flush(
    void)
{
    /* The write waits for its byte */
}

/* A reset by the watchdog does not keep these registers (5.3.6.8, page 73) */
void gate_test_board_set_kept(
    uint16_t value)
{
    NRF_POWER->GPREGRET = value & 0xff;
    NRF_POWER->GPREGRET2 = value >> 8;
}

uint16_t gate_test_board_get_kept(
    void)
{
    return (uint16_t) ((NRF_POWER->GPREGRET2 & 0xff) << 8 | (NRF_POWER->GPREGRET & 0xff));
}

void gate_test_board_set_regions(
    void *stage,
    uint32_t size)
{
    (void) size;
    __DSB();
    /* platform.c has no region for the flash, and code without privilege needs one */
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(GATE_TEST_BOARD_REGION_FLASH, 0),
        ARM_MPU_RASR(0, ARM_MPU_AP_RO, 0, 0, 1, 0, 0, ARM_MPU_REGION_SIZE_1MB));
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(GATE_TEST_BOARD_REGION_TIMER, NRF_TIMER3_BASE),
        ARM_MPU_RASR(1, ARM_MPU_AP_FULL, 0, 1, 0, 1, 0, ARM_MPU_REGION_SIZE_4KB));
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(GATE_TEST_BOARD_REGION_STAGE, (uint32_t) stage),
        ARM_MPU_RASR(1, ARM_MPU_AP_FULL, 1, 0, 0, 0, 0, ARM_MPU_REGION_SIZE_8KB));
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(GATE_TEST_BOARD_REGION_RAM, GATE_TEST_BOARD_RAM),
        ARM_MPU_RASR(0, ARM_MPU_AP_URO, 1, 0, 0, 0, 0, ARM_MPU_REGION_SIZE_256KB));
    __DSB();
    __ISB();
}

void gate_test_board_timer_init(
    void)
{
    NRF_TIMER3->TASKS_STOP = 1;
    NRF_TIMER3->MODE = TIMER_MODE_MODE_Timer << TIMER_MODE_MODE_Pos;
    NRF_TIMER3->BITMODE = TIMER_BITMODE_BITMODE_16Bit << TIMER_BITMODE_BITMODE_Pos;
    NRF_TIMER3->PRESCALER = 0;
    NRF_TIMER3->EVENTS_COMPARE[0] = 0;
    NRF_TIMER3->INTENSET = TIMER_INTENSET_COMPARE0_Msk;
}

static void gate_test_board_timer_clear(
    void)
{
    NRF_TIMER3->TASKS_STOP = 1;
    NRF_TIMER3->TASKS_CLEAR = 1;
    NRF_TIMER3->EVENTS_COMPARE[0] = 0;
}

void gate_test_board_timer_set(
    uint32_t ticks)
{
    gate_test_board_timer_clear();
    NRF_TIMER3->CC[0] = ticks;
    NRF_TIMER3->INTENSET = TIMER_INTENSET_COMPARE0_Msk;
    /* The read waits for the writes before it */
    (void) NRF_TIMER3->CC[0];
    __DSB();
}

void gate_test_board_timer_run(
    void)
{
    gate_test_board_timer_clear();
    NRF_TIMER3->INTENCLR = TIMER_INTENCLR_COMPARE0_Msk;
    NRF_TIMER3->TASKS_START = 1;
}

uint32_t gate_test_board_timer_take(
    void)
{
    const uint32_t ticks = gate_test_board_timer_get() - NRF_TIMER3->CC[0];

    NRF_TIMER3->TASKS_STOP = 1;
    NRF_TIMER3->EVENTS_COMPARE[0] = 0;
    /* The event reaches the interrupt controller late, and would start the interrupt again (6.1.8, page 104) */
    (void) NRF_TIMER3->EVENTS_COMPARE[0];
    __DSB();
    return ticks;
}

void gate_test_board_stop_interrupts(
    void)
{
    SysTick->CTRL &= ~SysTick_CTRL_TICKINT_Msk;
    NVIC_DisableIRQ(TIMER4_IRQn);
}
