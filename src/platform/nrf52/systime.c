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

#include "systime.h"

#include "lib/counter.h"
#include "nrf.h"

#include <stdbool.h>

#define SYSTIME_TIMER NRF_TIMER4

/* The base clock of the timer is 16 MHz / 2^PRESCALER (nRF52840 PS v1.7, 6.30, page 463) */
#define SYSTIME_PRESCALER 4

/* The capture register, shared by all callers */
#define SYSTIME_CC 0

/* The compare register for the overflow: its event comes when the counter is incremented to 0, not at the start
 * (6.30.2, page 463) */
#define SYSTIME_CC_OVERFLOW 1

#define SYSTIME_BITS 32

/* Counted by the interrupt of the overflow, every 71 minutes */
static volatile uint32_t systime_overflows = 0;

/*
 * Runs from the crystal that platform_init() starts. The width and the prescaler are written while the timer is
 * stopped, its state after a reset (nRF52840 PS v1.7, 6.30, page 463).
 */
void systime_init(
    void)
{
    SYSTIME_TIMER->MODE = TIMER_MODE_MODE_Timer << TIMER_MODE_MODE_Pos;
    SYSTIME_TIMER->BITMODE = TIMER_BITMODE_BITMODE_32Bit << TIMER_BITMODE_BITMODE_Pos;
    SYSTIME_TIMER->PRESCALER = SYSTIME_PRESCALER;
    SYSTIME_TIMER->CC[SYSTIME_CC_OVERFLOW] = 0;
    SYSTIME_TIMER->INTENSET = 1UL << (TIMER_INTENSET_COMPARE0_Pos + SYSTIME_CC_OVERFLOW);
    NVIC_SetPriority(TIMER4_IRQn, 0); /* Above all readers */
    NVIC_EnableIRQ(TIMER4_IRQn);
    SYSTIME_TIMER->TASKS_START = 1;
}

/*
 * The counter is readable only through a capture. Invariant: CC holds a counter value taken between the call and the
 * return, although all callers share it and nothing is locked. The value is the own capture, or that of a caller that
 * interrupted between the capture and the read. The latter is later than the own capture and earlier than the read, so
 * the interrupted caller returns a later time that is still valid, and none before that of the interrupting caller.
 */
uint64_t systime_get_us(
    void)
{
    uint32_t overflows;
    uint32_t low;
    bool pending;

    do {
        overflows = systime_overflows;
        SYSTIME_TIMER->TASKS_CAPTURE[SYSTIME_CC] = 1;
        low = SYSTIME_TIMER->CC[SYSTIME_CC];
        pending = SYSTIME_TIMER->EVENTS_COMPARE[SYSTIME_CC_OVERFLOW] != 0;
    } while (systime_overflows != overflows);

    return counter_extend(overflows, low, pending, SYSTIME_BITS);
}

void TIMER4_IRQHandler(
    void)
{
    if (SYSTIME_TIMER->EVENTS_COMPARE[SYSTIME_CC_OVERFLOW] != 0) {
        SYSTIME_TIMER->EVENTS_COMPARE[SYSTIME_CC_OVERFLOW] = 0;
        /* The read makes the write take effect before the return, else the interrupt is entered again */
        (void) SYSTIME_TIMER->EVENTS_COMPARE[SYSTIME_CC_OVERFLOW];
        systime_overflows++;
    }
}
