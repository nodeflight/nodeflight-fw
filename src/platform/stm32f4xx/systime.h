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

#pragma once

#include "stm32.h"

#include <stdint.h>

/*
 * The system time runs on TIM7, a basic timer, where the chip has one (F405, F446). The F411 has no basic timer
 * (RM0383 rev 4, sections 12-14: TIM1 to TIM5, TIM9 to TIM11); it runs on TIM11, which shares its interrupt with
 * the trigger and commutation interrupt of TIM1. systime.c then defines TIM1_TRG_COM_TIM11_IRQHandler, and timer.c
 * leaves it out. The F411 chip node of stm32f4xx.nfchip has no tim11 instance.
 */
#if defined(TIM7)
#define SYSTIME_TIM         TIM7
#define SYSTIME_IRQN        TIM7_IRQn
#define SYSTIME_IRQ_HANDLER TIM7_IRQHandler
#else
#define SYSTIME_TIM         TIM11
#define SYSTIME_IRQN        TIM1_TRG_COM_TIM11_IRQn
#define SYSTIME_IRQ_HANDLER TIM1_TRG_COM_TIM11_IRQHandler
#define SYSTIME_ON_TIM11    1
#endif

/**
 * Provide a high resolution runtime counter
 *
 * To be able to measure timings with enough accuracy, a hardware timer is
 * required at at least microsecond resolution.
 *
 * provide a simple to access runtime counter that runs from system start, that
 * is always provided indepdendent of resource allocations.
 */

/**
 * Start the High resolution runtime counter
 */
void systime_init(void);

/**
 * Get current runtime in microseconds since start, without a wrap in the life of a device
 *
 * Callable from tasks and from interrupts of any priority, also with masked interrupts, as long as those are masked for
 * less than half a period of the counter: 32 ms
 */
uint64_t systime_get_us(void);

/**
 * Get current runtime in microseconds since start, the lower 32 bits of systime_get_us()
 *
 * Wraps around after about 71 minutes (2^32 us)
 */
static inline uint32_t systime_get_runtime(
    void)
{
    return (uint32_t) systime_get_us();
}
