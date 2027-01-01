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

#include "stm32f7xx.h"
#include "stm32f7xx_ll_dma.h"
#include "stm32f7xx_ll_exti.h"
#include "stm32f7xx_ll_pwr.h"
#include "stm32f7xx_ll_rcc.h"
#include "stm32f7xx_ll_gpio.h"
#include "stm32f7xx_ll_spi.h"
#include "stm32f7xx_ll_system.h"
#include "stm32f7xx_ll_tim.h"
#include "stm32f7xx_ll_usart.h"
#include "stm32f7xx_ll_usb.h"
#include "stm32f7xx_ll_utils.h"
#include "stm32f7xx_ll_wwdg.h"
#include "stm32f7xx_ll_rng.h"

#include <stdbool.h>

/*
 * Returns the clock of the timer `tim`, in Hz: HCLK for every timer, as platform.c sets TIMPRE and divides APB1 and
 * APB2 by at most 4
 */
static inline uint32_t stm32_timer_clock_hz(
    const TIM_TypeDef *tim)
{
    (void) tim;
    return SystemCoreClock;
}

/* The vector table of the boot loader in ROM, on the TCM interface as after a start with BOOT0 high (RM0431 rev 5, page
 * 63; RM0385 rev 9, page 75; RM0410 rev 5, page 82) */
#define STM32_BOOTLOADER_ADDRESS UINT32_C(0x00100000)

/*
 * Returns whether a jump to the boot loader works: on the F76x only without the dual bank options (AN2606 rev 71, 4.1,
 * page 37)
 */
static inline bool stm32_has_bootloader(
    void)
{
#if defined(FLASH_OPTCR_nDBANK)
    return (~FLASH->OPTCR & (FLASH_OPTCR_nDBANK | FLASH_OPTCR_nDBOOT)) == 0;
#else
    return true;
#endif
}

/* Brings the vector table to that of the boot loader */
static inline void stm32_bootloader_map(
    void)
{
    SCB->VTOR = STM32_BOOTLOADER_ADDRESS;
}
