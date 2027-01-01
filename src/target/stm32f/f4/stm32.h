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

/* Just to be able to include the correct HAL drivers independent of platform */

#include "stm32f4xx.h"
#include "stm32f4xx_ll_adc.h"
#include "stm32f4xx_ll_dma.h"
#include "stm32f4xx_ll_exti.h"
#include "stm32f4xx_ll_pwr.h"
#include "stm32f4xx_ll_rcc.h"
#include "stm32f4xx_ll_gpio.h"
#include "stm32f4xx_ll_spi.h"
#include "stm32f4xx_ll_system.h"
#include "stm32f4xx_ll_tim.h"
#include "stm32f4xx_ll_usart.h"
#include "stm32f4xx_ll_usb.h"
#include "stm32f4xx_ll_utils.h"
#include "stm32f4xx_ll_wwdg.h"
#include "stm32f4xx_ll_rng.h"

#include <stdbool.h>

/*
 * Returns the clock of the timer `tim`, in Hz. TIMPRE stays at its reset value 0 (the F405 has none): a timer runs
 * at the clock of its APB bus, twice that when the prescaler of the bus is not 1 (RM0090 rev 23, 7.2, page 218;
 * RM0383 rev 4, 6.2, page 95; RM0390 rev 9, 6.2, page 119). TIM1 and TIM8 to TIM11 are on APB2, the others on APB1.
 */
static inline uint32_t stm32_timer_clock_hz(
    const TIM_TypeDef *tim)
{
    uint32_t ppre = ((uintptr_t) tim < APB2PERIPH_BASE) ? (RCC->CFGR & RCC_CFGR_PPRE1) >> RCC_CFGR_PPRE1_Pos
                                                        : (RCC->CFGR & RCC_CFGR_PPRE2) >> RCC_CFGR_PPRE2_Pos;

    /* PPREx: 0xx HCLK, 100 HCLK/2, 101 HCLK/4, 110 HCLK/8, 111 HCLK/16 */
    return ppre < 4 ? SystemCoreClock : SystemCoreClock >> (ppre - 4);
}

/* The vector table of the boot loader in ROM (RM0090 rev 23, page 71; RM0383 rev 4, page 42; RM0390 rev 9, page 62) */
#define STM32_BOOTLOADER_ADDRESS UINT32_C(0x1fff0000)

static inline bool stm32_has_bootloader(
    void)
{
    return true;
}

/* Maps the ROM at address 0, where the vector table is after a reset, as after a start with BOOT0 high */
static inline void stm32_bootloader_map(
    void)
{
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    __DSB();
    LL_SYSCFG_SetRemapMemory(LL_SYSCFG_REMAP_SYSTEMFLASH);
    __DSB();
    RCC->APB2ENR &= ~RCC_APB2ENR_SYSCFGEN;
}
