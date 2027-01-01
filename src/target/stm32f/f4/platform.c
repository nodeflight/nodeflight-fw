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

#include "lib/prng.h"

#include "target/cortex_m/stack_guard.h"
#include "target/stm32f/reset_cause.h"
#include "target/stm32f/watchdog.h"

#include "core/platform.h"

/*
 * The clocks, at the frequencies Betaflight runs: SYSCLK from the main PLL on the HSE crystal (HSE_VALUE, 8 MHz, of
 * stm32.pbb), VCO input 2 MHz (PLLM 4), 48 MHz for USB OTG FS. The limits: VCO input 1 to 2 MHz, VCO output 100 to
 * 432 MHz (RM0090 rev 23, 7.3.2, page 227; RM0383 rev 4, 6.3.2, page 106; RM0390 rev 9, 6.3.2, page 130); APB1 and
 * APB2 at most 42 and 84 MHz (F405), 50 and 100 MHz (F411), 45 and 90 MHz (F446) (RM0090 rev 23, 7.2, page 218;
 * RM0383 rev 4, 6.2, page 95; RM0390 rev 9, 6.2, page 119). The wait states are those of 2.7 to 3.6 V.
 *
 * F405: VCO 336 MHz, SYSCLK 168 MHz, PLLQ 48 MHz for USB and the RNG. APB1 42 MHz, APB2 84 MHz. 5 wait states
 * (RM0090 rev 23, table 11, page 81).
 *
 * F411: VCO 384 MHz, SYSCLK 96 MHz, PLLQ 48 MHz. APB1 48 MHz, APB2 96 MHz. 3 wait states (RM0383 rev 4, table 5,
 * page 45); Betaflight sets 2, which the table allows up to 90 MHz only.
 *
 * F446: VCO 360 MHz, SYSCLK 180 MHz, which needs the over-drive mode (RM0390 rev 9, 5.1.4, pages 96-97). PLLQ
 * 45 MHz, unused. 48 MHz from PLLSAI: VCO input 2 MHz (PLLSAIM 4), VCO 192 MHz, PLLSAIP 4 (RM0390 rev 9, 6.3.24,
 * pages 163-164); Betaflight has the same VCO from a 1 MHz input. APB1 45 MHz, APB2 90 MHz. 5 wait states
 * (RM0390 rev 9, table 5, page 66).
 */
#if defined(STM32F405xx)
#define PLATFORM_PLLN     168
#define PLATFORM_PLLP     LL_RCC_PLLP_DIV_2
#define PLATFORM_PLLQ     LL_RCC_PLLQ_DIV_7
#define PLATFORM_APB1_DIV LL_RCC_APB1_DIV_4
#define PLATFORM_APB2_DIV LL_RCC_APB2_DIV_2
#define PLATFORM_LATENCY  LL_FLASH_LATENCY_5
#elif defined(STM32F411xE)
#define PLATFORM_PLLN     192
#define PLATFORM_PLLP     LL_RCC_PLLP_DIV_4
#define PLATFORM_PLLQ     LL_RCC_PLLQ_DIV_8
#define PLATFORM_APB1_DIV LL_RCC_APB1_DIV_2
#define PLATFORM_APB2_DIV LL_RCC_APB2_DIV_1
#define PLATFORM_LATENCY  LL_FLASH_LATENCY_3
#elif defined(STM32F446xx)
#define PLATFORM_PLLN     180
#define PLATFORM_PLLP     LL_RCC_PLLP_DIV_2
#define PLATFORM_PLLQ     LL_RCC_PLLQ_DIV_8
#define PLATFORM_APB1_DIV LL_RCC_APB1_DIV_4
#define PLATFORM_APB2_DIV LL_RCC_APB2_DIV_2
#define PLATFORM_LATENCY  LL_FLASH_LATENCY_5
#else
#error "[platform error]: Unknown STM32F4 chip, no clock configuration"
#endif

static void platform_clock_config(void);

#if !defined(RNG)
/* Conversions while seeding, alternating between the temperature sensor and VREFINT */
#define PLATFORM_NOISE_SAMPLES 64

/*
 * Polls of one conversion before it counts as lost. A conversion takes 492 ADC clocks of 4 PCLK2 cycles, and PCLK2
 * is at least half the CPU clock: at most 3936 CPU cycles, against at least 2^16 for the polls.
 */
#define PLATFORM_NOISE_POLLS (UINT32_C(1) << 16)

static prng_t platform_prng;

/*
 * Absorbs the unique ID of the chip and the low-bit noise of ADC1 on the internal temperature sensor and VREFINT into
 * prng
 *
 * Needs the clocks of platform_init(): ADC1 runs on PCLK2. Leaves ADC1 at its reset state, with its clock enable as
 * found. Bounded: a conversion that does not finish costs a timeout, not a hang.
 */
static void platform_noise_absorb(
    prng_t *prng)
{
    const uint32_t *uid = (const uint32_t *) UID_BASE;
    uint32_t clock_en = RCC->APB2ENR & RCC_APB2ENR_ADC1EN;

    for (uint32_t i = 0; i < 3; i++) {
        prng_absorb(prng, uid[i]);
    }

    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    __DSB();

    /*
     * ADCCLK at most 36 MHz: PCLK2 / 4 is 24 MHz on the F411 and 22.5 MHz on the F446 with the clocks above. 480
     * cycles are above the 10 us of sampling that the temperature sensor and VREFINT need: a settled sample carries
     * the noise of the sensor and the ADC, not the charge left from the other channel, which is deterministic.
     */
    LL_ADC_SetCommonClock(__LL_ADC_COMMON_INSTANCE(ADC1), LL_ADC_CLOCK_SYNC_PCLK_DIV4);
    LL_ADC_SetCommonPathInternalCh(__LL_ADC_COMMON_INSTANCE(ADC1), LL_ADC_PATH_INTERNAL_TEMPSENSOR);
    LL_ADC_SetChannelSamplingTime(ADC1, LL_ADC_CHANNEL_TEMPSENSOR, LL_ADC_SAMPLINGTIME_480CYCLES);
    LL_ADC_SetChannelSamplingTime(ADC1, LL_ADC_CHANNEL_VREFINT, LL_ADC_SAMPLINGTIME_480CYCLES);
    LL_ADC_Enable(ADC1);

    /*
     * The first conversions fall into the start-up of the ADC and the temperature sensor: their values are off, but
     * still mixed in, which costs nothing
     */
    for (uint32_t i = 0; i < PLATFORM_NOISE_SAMPLES; i++) {
        uint32_t polls = PLATFORM_NOISE_POLLS;

        LL_ADC_REG_SetSequencerRanks(
            ADC1, LL_ADC_REG_RANK_1, (i & 1) ? LL_ADC_CHANNEL_VREFINT : LL_ADC_CHANNEL_TEMPSENSOR);
        LL_ADC_REG_StartConversionSWStart(ADC1);
        while (!LL_ADC_IsActiveFlag_EOCS(ADC1) && --polls != 0) {
        }
        /* Reading DR clears EOC */
        prng_absorb(prng, LL_ADC_REG_ReadConversionData12(ADC1));
    }

    /* The reset of all ADCs, common registers included, leaves them as after power-on for their later users */
    RCC->APB2RSTR |= RCC_APB2RSTR_ADCRST;
    RCC->APB2RSTR &= ~RCC_APB2RSTR_ADCRST;
    RCC->APB2ENR = (RCC->APB2ENR & ~RCC_APB2ENR_ADC1EN) | clock_en;
    __DSB();
}
#endif

void platform_init(
    void)
{
    /* Don't use priority grouping... */
    NVIC_SetPriorityGrouping(0);

    /* Before the interrupts, which use the main stack */
    stack_guard_enable();

    reset_cause_init();

    /*
     * Only the clock of PWR during the clock setup: no peripheral clock may be enabled during the switch to the
     * over-drive mode of the F446 (RM0390 rev 9, 5.1.4, page 97)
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

#if defined(RNG)
    LL_RNG_Enable(RNG);
#else
    prng_init(&platform_prng, 0);
    platform_noise_absorb(&platform_prng);
#endif
}

void platform_post_init(
    void)
{
    watchdog_start();
}

/*
 * Sets the clocks in the order of RM0390 rev 9, 5.1.4, pages 96-97, which the F405 and F411 also follow: voltage
 * scale, PLL on, over-drive (F446) while the PLL locks, flash wait states and bus prescalers, then SYSCLK from the
 * PLL. The over-drive needs the PLL on, so the PLL starts before the wait states.
 */
static void platform_clock_config(
    void)
{
    /* The HSE is a crystal on the boards that run Betaflight, not a clock input as on the NUCLEO boards */
    LL_RCC_HSE_Enable();
    while (!LL_RCC_HSE_IsReady()) {
    }

    /* While the PLL is off: VOS, PLLM, PLLN, PLLP and PLLQ are written only then */
    LL_PWR_SetRegulVoltageScaling(LL_PWR_REGU_VOLTAGE_SCALE1);

    /* LL_RCC_PLL_ConfigDomain_SYS is not used: on the F446 it also writes PLLP into PLLR */
    LL_RCC_PLL_ConfigDomain_48M(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_4, PLATFORM_PLLN, PLATFORM_PLLQ);
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLLP, PLATFORM_PLLP);
#if defined(RCC_DCKCFGR2_CK48MSEL)
    /* PLLSAI of the F446 for 48 MHz. Its call also writes PLLSRC, which only a stopped main PLL takes. */
    LL_RCC_PLLSAI_ConfigDomain_48M(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLSAIM_DIV_4, 96, LL_RCC_PLLSAIP_DIV_4);
#endif
    LL_RCC_PLL_Enable();

#if defined(PWR_CR_ODEN)
    /* Over-drive while the PLL locks, on HSI: RM0390 rev 9, 5.1.4, steps 3 to 5, page 96 */
    LL_PWR_EnableOverDriveMode();
    while (!LL_PWR_IsActiveFlag_OD()) {
    }
    LL_PWR_EnableOverDriveSwitching();
    while (!LL_PWR_IsActiveFlag_ODSW()) {
    }
#endif

    /* The wait states before the faster clock: RM0090 rev 23, 3.5.1, page 81 */
    LL_FLASH_SetLatency(PLATFORM_LATENCY);
    while (LL_FLASH_GetLatency() != PLATFORM_LATENCY) {
    }
    /* Prefetch: no effect on revision A of the F405 (ES0182 rev 19, 2.2.1, page 8) */
    LL_FLASH_EnablePrefetch();
    LL_FLASH_EnableInstCache();
    LL_FLASH_EnableDataCache();

    LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);
    LL_RCC_SetAPB1Prescaler(PLATFORM_APB1_DIV);
    LL_RCC_SetAPB2Prescaler(PLATFORM_APB2_DIV);

    while (!LL_RCC_PLL_IsReady()) {
    }
    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL);
    while (LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_PLL) {
    }

#if defined(RCC_DCKCFGR2_CK48MSEL)
    /* The clocks beside the main PLL after the switch (RM0390 rev 9, 5.1.4, step 9, page 97) */
    LL_RCC_PLLSAI_Enable();
    while (!LL_RCC_PLLSAI_IsReady()) {
    }
    LL_RCC_SetCK48MClockSource(LL_RCC_CK48M_CLKSOURCE_PLLSAI);
#endif

    /* From the registers and HSE_VALUE: the timers and LL_USART_Init read it */
    SystemCoreClockUpdate();
}

/**
 * Get a random number
 *
 * Does not have to be thread safe. The F405 has a hardware RNG; the F411 and F446 have none and use the
 * pseudo-random generator of lib/prng.h, seeded at init from ADC noise.
 */
uint32_t platform_random_get(
    void)
{
#if defined(RNG)
    while (!LL_RNG_IsActiveFlag_DRDY(RNG)) {
    }
    return LL_RNG_ReadRandData32(RNG);
#else
    return prng_get(&platform_prng);
#endif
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
