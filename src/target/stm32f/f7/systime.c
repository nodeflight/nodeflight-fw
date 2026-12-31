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

#include "stm32.h"
#include "systime.h"

#include "integration/fast_code.h"
#include "lib/counter.h"

#include <stdbool.h>

#define SYSTIME_BITS 16

/* Counted by the update interrupt */
static volatile uint32_t systime_overflows = 0;

void systime_init(
    void)
{
    LL_TIM_Init(
        TIM7,
        &(LL_TIM_InitTypeDef) {
            .Prescaler = (SystemCoreClock / 1000000) - 1, /* Prescale down to 1us */
            .CounterMode = LL_TIM_COUNTERMODE_UP,
            .Autoreload = 0xffff,
            .ClockDivision = LL_TIM_CLOCKDIVISION_DIV1,
            .RepetitionCounter = 0,
        });
    LL_TIM_EnableCounter(TIM7);
    LL_TIM_EnableIT_UPDATE(TIM7);
    NVIC_SetPriority(TIM7_IRQn, 0); /* The update needs to be atomic, prio 0 */
    NVIC_EnableIRQ(TIM7_IRQn);
}

FAST_CODE uint64_t systime_get_us(
    void)
{
    uint32_t overflows;
    uint32_t low;
    bool pending;

    do {
        overflows = systime_overflows;
        low = LL_TIM_GetCounter(TIM7);
        pending = LL_TIM_IsActiveFlag_UPDATE(TIM7);
    } while (systime_overflows != overflows);

    return counter_extend(overflows, low, pending, SYSTIME_BITS);
}

void TIM7_IRQHandler(
    void)
{
    if (LL_TIM_IsActiveFlag_UPDATE(TIM7)) {
        LL_TIM_ClearFlag_UPDATE(TIM7);
        systime_overflows++;
    }
}
