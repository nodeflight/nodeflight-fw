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
#include "FreeRTOS.h"

#include "target/cortex_m/stack_guard.h"
#include "target/stm32f/reset_cause.h"
#include "target/stm32f/resource/gpio.h"
#include "target/stm32f/watchdog.h"

#include "core/platform.h"

#include "integration/heap.h"

#include <stdbool.h>

/*
 * The clocks, the same on the F722, F745, F746 and F765: SYSCLK 216 MHz from the main PLL on the HSE of 8 MHz
 * (HSE_VALUE of stm32.pbb): the MCO of the ST-LINK on the NUCLEO boards, a crystal on flight controllers. VCO input
 * 1 MHz (PLLM 8), VCO 432 MHz (PLLN 432), PLLP 2, PLLQ 9 for 48 MHz. AHB 216 MHz, APB1 54 MHz, APB2 108 MHz, the
 * maximum (RM0431 rev 5, 5.3.3, page 148; RM0385 rev 9, 5.3.3, page 151). These need the over-drive mode: without it
 * 45 and 90 MHz (DS11532 rev 9, 6.3.1, table 17, page 109, also the PPRE cautions of RM0410 rev 5, 5.3.3, page 170).
 * Above 180 MHz the over-drive mode is required, and 210 to 216 MHz at 2.7 to 3.6 V takes 7 wait states (RM0431 rev 5,
 * 3.3.2, table 5, page 71; RM0385 rev 9, 3.3.2, table 5, page 80; RM0410 rev 5, 3.3.2, table 7, page 91).
 */
#define PLATFORM_LATENCY LL_FLASH_LATENCY_7

/*
 * Polls of one clock step before it counts as failed. Each poll takes at least one CPU cycle on the 16 MHz HSI: at
 * least 65 ms, against a PLL lock time of at most 300 us and an over-drive switch of at most 100 us (DS11853 rev 10,
 * tables 44 and 23, pages 136 and 111).
 */
#define PLATFORM_CLOCK_POLLS (UINT32_C(1) << 20)

/*
 * Measurement of the HSE: periods of its 1 MHz division that one capture spans, captures of one measurement, and polls
 * for one capture, at least 256 us against its 8 us. The limit of 1/8 is above the error of the HSI, -8 to 4.5 % over
 * the temperature (DS10916 rev 5, table 42, page 133), and well below the distance to another usual crystal.
 */
#define PLATFORM_HSE_CAPTURE_PERIODS 8
#define PLATFORM_HSE_CAPTURES        16
#define PLATFORM_HSE_CAPTURE_POLLS   (UINT32_C(1) << 12)
#define PLATFORM_HSE_TICKS           (HSI_VALUE / 1000000 * PLATFORM_HSE_CAPTURE_PERIODS * PLATFORM_HSE_CAPTURES)
#define PLATFORM_HSE_TICKS_ERROR_MAX (PLATFORM_HSE_TICKS / 8)

static void platform_clock_config(void);
static void platform_memory_config(void);

/*
 * The pool of integration/heap.h. The static data starts in the DTCM of the STM32F722, F745 and F746, while the end of the
 * heap lies in the slower SRAM. Room for 12 tasks of stages with a control block of 128 bytes and a gate of 808, 4 blocks
 * of the table of kernel objects with 128, and 6 schedules with 128, the name included. What comes later is in the heap,
 * where a call takes longer
 */
static uint8_t platform_heap_fast[12 * (128 + 808) + 4 * 128 + 6 * 128] __attribute__((aligned(8)));

void platform_init(
    void)
{
    /* Don't use priority grouping... */
    NVIC_SetPriorityGrouping(0);

    /* Before the clock setup, which can restart the device */
    reset_cause_init();

    /*
     * Only the clock of PWR during the clock setup: no peripheral clock may be enabled during the switch to the
     * over-drive mode (RM0431 rev 5, 4.1.4, page 104; RM0385 rev 9, 4.1.4, page 107; RM0410 rev 5, 4.1.6, page 125)
     */
    RCC->APB1ENR = RCC_APB1ENR_PWREN;
    __DSB();

    platform_clock_config();

    /* Enable all peripheral clocks. Current consumption can be optimized later */
    RCC->AHB1ENR = 0xffffffff;
    RCC->AHB2ENR = 0xffffffff;
    RCC->AHB3ENR = 0xffffffff;
    RCC->APB1ENR = 0xffffffff;
    RCC->APB2ENR = 0xffffffff;
    __DSB();

    platform_memory_config();
    heap_set_fast(platform_heap_fast, sizeof(platform_heap_fast));

    LL_RNG_Enable(RNG);
}

void platform_post_init(
    void)
{
    watchdog_start();
}

/*
 * Sets the MPU and enables the L1 caches. The I-cache and the D-cache serve the code and the constants in flash, which
 * the CPU reads on the AXIM interface without the ART accelerator. The SRAM is not cacheable: the drivers hand buffers
 * in SRAM to DMA (UART TX, SPI, timer pulses) without cache maintenance. Write-through would keep DMA reads coherent,
 * but Arm erratum 1259864 can return stale data from write-through memory and has no workaround (ES0360 rev 5, 2.1.1,
 * page 6; ES0290 rev 7, 2.1.1, page 7). Flash stays write-through by the default memory map, which the erratum does not
 * affect, as it takes no stores. The DTCM, the first 64 KiB of the region (128 KiB on the F765), bypasses the cache
 * anyway.
 *
 * Region 0: 0x20000000 to 0x2007ffff, all SRAM of the F722 to the F765, normal memory, not cacheable (TEX 1, C 0, B 0;
 * PM0253 rev 6, 4.6.6, table 91, page 228). PRIVDEFENA keeps the default memory map elsewhere, for the tasks too, as
 * they run privileged. The MPU is set before the D-cache is enabled, so no SRAM line is allocated.
 *
 * Region 1: 0x00000000 to 0x1fffffff, the fast code and the flash, read only for all code, with the attributes of the
 * flash in the default map (TEX 0, C 1, B 0). A write there ends in MemManage. Nothing writes the flash through its
 * address.
 *
 * Region 2: 0x00000000 to 0x00001fff, no access and no code, for null pointers and the fields of a struct there. This
 * is the lower half of the ITCM RAM of 16 KiB (RM0385 rev 9, page 70; RM0410 rev 5, page 77; RM0431 rev 5, page 58).
 * The upper half holds the fast code: the region has 16 KiB, with its upper four parts of 2 KiB switched off. It lies
 * in region 1 and needs the higher number: where regions overlap, the highest number wins (DDI 0403E.e, B3.5.3, page
 * B3-633).
 *
 * The region of stack_guard.h detects an overflow of the main stack.
 *
 * HFNMIENA keeps the regions in HardFault, where the MPU is off otherwise. The default map makes the SRAM cacheable:
 * the return frame that fault_irq.c writes there would stay in the D-cache, and the exception return reads the SRAM.
 */
static void platform_memory_config(
    void)
{
    ARM_MPU_Disable();
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(0, RAMDTCM_BASE), ARM_MPU_RASR(0, ARM_MPU_AP_FULL, 1, 0, 0, 0, 0, ARM_MPU_REGION_SIZE_512KB));
    ARM_MPU_SetRegion(ARM_MPU_RBAR(1, 0), ARM_MPU_RASR(0, ARM_MPU_AP_RO, 0, 0, 1, 0, 0, ARM_MPU_REGION_SIZE_512MB));
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(2, RAMITCM_BASE), ARM_MPU_RASR(1, ARM_MPU_AP_NONE, 0, 0, 0, 0, 0xf0, ARM_MPU_REGION_SIZE_16KB));
    stack_guard_set();
    ARM_MPU_Enable(MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_HFNMIENA_Msk);

    SCB_EnableICache();
    SCB_EnableDCache();
}

/*
 * Waits for (*reg & mask) == value, at most the number of polls. Not inlined: at -O3 the inlined waits take more code.
 *
 * @return true when the value is there
 */
static __attribute__((noinline)) bool platform_clock_poll(
    const volatile uint32_t *reg,
    uint32_t mask,
    uint32_t value,
    uint32_t polls)
{
    while ((*reg & mask) != value) {
        if (--polls == 0) {
            return false;
        }
    }
    return true;
}

/*
 * Waits for (*reg & mask) == value, and stops at a breakpoint after PLATFORM_CLOCK_POLLS polls: a missing HSE or a
 * failed PLL or regulator stops here instead of hanging silently. Without a debugger the breakpoint escalates to a
 * HardFault. A debugger that resumes continues the wait.
 */
static __attribute__((noinline)) void platform_clock_wait(
    const volatile uint32_t *reg,
    uint32_t mask,
    uint32_t value)
{
    while (!platform_clock_poll(reg, mask, value, PLATFORM_CLOCK_POLLS)) {
        asm("bkpt 255");
    }
}

/*
 * Measures the HSE against the HSI, the clock of TIM11 before the switch to the PLL, over 128 us (RM0385 rev 9, 5.2.11,
 * page 144; RM0410 rev 5, page 162; RM0431 rev 5, page 141). HSERDY does not prove a clock: in bypass mode, OSC_IN is a
 * plain input, and noise on it can set the flag. The PLL then runs at a wrong rate.
 *
 * @return true if the HSE has HSE_VALUE
 */
static bool platform_hse_is_valid(
    void)
{
    uint32_t start = 0;
    uint32_t ticks = 0;
    bool found = true;

    LL_RCC_SetRTC_HSEPrescaler(HSE_VALUE / 1000000 << RCC_CFGR_RTCPRE_Pos);
    RCC->APB2ENR = RCC_APB2ENR_TIM11EN;
    __DSB();
    TIM11->OR = TIM11_OR_TI1_RMP_1;
    TIM11->CCMR1 = TIM_CCMR1_CC1S_0 | TIM_CCMR1_IC1PSC;
    TIM11->CCER = TIM_CCER_CC1E;
    TIM11->CR1 = TIM_CR1_CEN;

    /* The first capture can have an incomplete period before it */
    for (uint32_t i = 0; found && i <= PLATFORM_HSE_CAPTURES; i++) {
        found = platform_clock_poll(&TIM11->SR, TIM_SR_CC1IF, TIM_SR_CC1IF, PLATFORM_HSE_CAPTURE_POLLS);
        ticks = TIM11->CCR1;
        if (i == 0) {
            start = ticks;
        }
    }
    ticks = (ticks - start) & 0xffff;

    /* No peripheral clock may be enabled during the switch to the over-drive mode */
    RCC->APB2RSTR = RCC_APB2RSTR_TIM11RST;
    RCC->APB2RSTR = 0;
    RCC->APB2ENR = 0;
    __DSB();
    LL_RCC_SetRTC_HSEPrescaler(LL_RCC_RTC_NOCLOCK);

    return found && ticks >= PLATFORM_HSE_TICKS - PLATFORM_HSE_TICKS_ERROR_MAX &&
           ticks <= PLATFORM_HSE_TICKS + PLATFORM_HSE_TICKS_ERROR_MAX;
}

/*
 * Turns the HSE on, in crystal or bypass mode. HSEBYP is written only while the HSE is off (RM0385 rev 9, 5.3.1, page
 * 146).
 *
 * @return true if the HSE runs at HSE_VALUE
 */
static bool platform_hse_try(
    uint32_t bypass)
{
    CLEAR_BIT(RCC->CR, RCC_CR_HSEON);
    platform_clock_wait(&RCC->CR, RCC_CR_HSERDY, 0);
    MODIFY_REG(RCC->CR, RCC_CR_HSEBYP, bypass);
    LL_RCC_HSE_Enable();
    return platform_clock_poll(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY, PLATFORM_CLOCK_POLLS) && platform_hse_is_valid();
}

/*
 * Starts the HSE, a crystal or an external clock: one firmware serves both kinds of boards. The crystal mode comes
 * first, so a flight controller never uses the bypass. It also takes the MCO of the ST-LINK on the NUCLEO boards. The
 * data sheets do not specify an external clock without the bypass, so the bypass follows if the measurement fails.
 * Without a valid clock in either mode, the ROM boot loader starts, so a board without a reachable boot button takes
 * another firmware. The ROM needs the HSE for USB too, but detects its frequency (AN2606 rev 71, pages 239 and 241).
 * With a debugger attached, it stops at the breakpoint instead.
 */
static void platform_hse_start(
    void)
{
    while (!platform_hse_try(0) && !platform_hse_try(RCC_CR_HSEBYP)) {
        if (!(CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) && platform_has_bootloader()) {
            platform_reset_bootloader();
        }
        asm("bkpt 255");
    }
}

/*
 * Sets the clocks in the order of the over-drive entry sequence (RM0431 rev 5, 4.1.4, page 104; RM0385 rev 9, 4.1.4,
 * page 107; RM0410 rev 5, 4.1.6, page 125): PLL on with SYSCLK on HSI, over-drive while the PLL locks, flash wait
 * states and bus prescalers, wait for the lock, then SYSCLK from the PLL. The wait states are read back before the
 * switch (RM0431 rev 5, 3.3.2, page 71; RM0385 rev 9, 3.3.2, page 80; RM0410 rev 5, 3.3.2, page 91).
 */
static void platform_clock_config(
    void)
{
    /* PLLCFGR and VOS take writes only while the PLL is off, which bootloader_start() makes sure of */
    LL_PWR_SetRegulVoltageScaling(LL_PWR_REGU_VOLTAGE_SCALE1);

    platform_hse_start();

    LL_RCC_PLL_ConfigDomain_48M(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_8, 432, LL_RCC_PLLQ_DIV_9);
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLLP, LL_RCC_PLLP_DIV_2);
    LL_RCC_PLL_Enable();

    /* ODSWEN only after ODRDY; the switch stalls the CPU, the PLL keeps locking */
    LL_PWR_EnableOverDriveMode();
    platform_clock_wait(&PWR->CSR1, PWR_CSR1_ODRDY, PWR_CSR1_ODRDY);
    LL_PWR_EnableOverDriveSwitching();
    platform_clock_wait(&PWR->CSR1, PWR_CSR1_ODSWRDY, PWR_CSR1_ODSWRDY);

    /*
     * No prefetch and no ART accelerator, as before: both work on the ITCM interface only (RM0431 rev 5, 3.3.2,
     * page 72), and the code runs from 0x08000000, the AXIM interface
     */
    LL_FLASH_SetLatency(PLATFORM_LATENCY);
    platform_clock_wait(&FLASH->ACR, FLASH_ACR_LATENCY, PLATFORM_LATENCY);

    LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);
    LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_4);
    LL_RCC_SetAPB2Prescaler(LL_RCC_APB2_DIV_2);

    platform_clock_wait(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY);
    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL);
    platform_clock_wait(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL);

    /* From the registers and HSE_VALUE: the timers and LL_USART_Init read it */
    SystemCoreClockUpdate();

    /* Keep all timers at HCLK with APB1 and APB2 divided: the timer code
     * calculates its prescalers from SystemCoreClock */
    LL_RCC_SetTIMPrescaler(LL_RCC_TIM_PRESCALER_FOUR_TIMES);

    LL_RCC_SetCK48MClockSource(LL_RCC_CK48M_CLKSOURCE_PLL);

    /* Setup clock sources for all UARTs/USARTs */
    LL_RCC_SetUSARTClockSource(LL_RCC_USART1_CLKSOURCE_PCLK2);
    LL_RCC_SetUSARTClockSource(LL_RCC_USART2_CLKSOURCE_PCLK1);
    LL_RCC_SetUSARTClockSource(LL_RCC_USART3_CLKSOURCE_PCLK1);
    LL_RCC_SetUSARTClockSource(LL_RCC_USART6_CLKSOURCE_PCLK2);

    LL_RCC_SetUARTClockSource(LL_RCC_UART4_CLKSOURCE_PCLK1);
    LL_RCC_SetUARTClockSource(LL_RCC_UART5_CLKSOURCE_PCLK1);
    LL_RCC_SetUARTClockSource(LL_RCC_UART7_CLKSOURCE_PCLK1);
    LL_RCC_SetUARTClockSource(LL_RCC_UART8_CLKSOURCE_PCLK1);
}

/**
 * Get a random number
 *
 * Does not have to be thread safe
 */
uint32_t platform_random_get(
    void)
{
    while (!LL_RNG_IsActiveFlag_DRDY(RNG)) {
    }
    return LL_RNG_ReadRandData32(RNG);
}

uint8_t platform_get_chip_id(
    const uint8_t **id)
{
    /* The 96-bit unique ID, in address order */
    *id = (const uint8_t *) UID_BASE;
    return 12;
}

void platform_reset(
    void)
{
    NVIC_SystemReset();
}
