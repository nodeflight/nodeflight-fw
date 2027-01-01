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
 * The NUCLEO-F746ZG, see gate_test_port.h. The log is USART3 on PD8, the ST-LINK, with the baud rate of the module stdout
 */

#include "../gate_test_port.h"

#include <stddef.h>

#define GATE_TEST_BOARD_BAUDRATE 1000000

/* Keys of the watchdog, and 4 s at the typical 32 kHz of its clock (RM0385 rev 9, 28.4) */
#define GATE_TEST_BOARD_IWDG_ENABLE  0xcccc
#define GATE_TEST_BOARD_IWDG_ACCESS  0x5555
#define GATE_TEST_BOARD_IWDG_RELOAD  0xaaaa
#define GATE_TEST_BOARD_IWDG_PR_64   4
#define GATE_TEST_BOARD_IWDG_TIMEOUT 2000

/* Opens the registers of the cycle counter, which are locked on the Cortex-M7 */
#define GATE_TEST_BOARD_DWT_KEY 0xC5ACCE55

/* bootloader.c has the last register */
#define GATE_TEST_BOARD_KEPT_REG RTC->BKP18R

/* The regions of the test, beside those of platform.c */
#define GATE_TEST_BOARD_REGION_RAM   0
#define GATE_TEST_BOARD_REGION_TIMER 3
#define GATE_TEST_BOARD_REGION_STAGE 4

_Static_assert(
    GATE_TEST_BOARD_TIMER_START == TIM9_BASE + offsetof(
                                                   TIM_TypeDef,
                                                   CR1) &&
        GATE_TEST_BOARD_TIMER_START_VALUE == (TIM_CR1_URS | TIM_CR1_CEN),
    "start of the timer");

void gate_test_board_start_watchdog(
    void)
{
    IWDG->KR = GATE_TEST_BOARD_IWDG_ENABLE;
    IWDG->KR = GATE_TEST_BOARD_IWDG_ACCESS;
    IWDG->PR = GATE_TEST_BOARD_IWDG_PR_64;
    IWDG->RLR = GATE_TEST_BOARD_IWDG_TIMEOUT;
    while (IWDG->SR != 0) {
    }
    gate_test_board_feed_watchdog();
}

void gate_test_board_init(
    void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = GATE_TEST_BOARD_DWT_KEY;

    LL_USART_Init(
        USART3,
        &(LL_USART_InitTypeDef) {
            .BaudRate = GATE_TEST_BOARD_BAUDRATE,
            .DataWidth = LL_USART_DATAWIDTH_8B,
            .StopBits = LL_USART_STOPBITS_1,
            .Parity = LL_USART_PARITY_NONE,
            .TransferDirection = LL_USART_DIRECTION_TX,
            .HardwareFlowControl = LL_USART_HWCONTROL_NONE,
            .OverSampling = LL_USART_OVERSAMPLING_16,
        });
    LL_USART_ConfigAsyncMode(USART3);
    LL_USART_Enable(USART3);

    LL_GPIO_SetPinPull(GPIOD, LL_GPIO_PIN_8, LL_GPIO_PULL_NO);
    LL_GPIO_SetPinSpeed(GPIOD, LL_GPIO_PIN_8, LL_GPIO_SPEED_FREQ_HIGH);
    LL_GPIO_SetAFPin_8_15(GPIOD, LL_GPIO_PIN_8, LL_GPIO_AF_7);
    LL_GPIO_SetPinMode(GPIOD, LL_GPIO_PIN_8, LL_GPIO_MODE_ALTERNATE);
}

void gate_test_board_feed_watchdog(
    void)
{
    IWDG->KR = GATE_TEST_BOARD_IWDG_RELOAD;
}

void gate_test_board_log_write(
    char c)
{
    while (!LL_USART_IsActiveFlag_TXE(USART3)) {
    }
    LL_USART_TransmitData8(USART3, (uint8_t) c);
}

void gate_test_board_log_flush(
    void)
{
    while (!LL_USART_IsActiveFlag_TC(USART3)) {
    }
}

void gate_test_board_set_kept(
    uint16_t value)
{
    LL_PWR_EnableBkUpAccess();
    while (!LL_PWR_IsEnabledBkUpAccess()) {
    }
    GATE_TEST_BOARD_KEPT_REG = value;
    (void) GATE_TEST_BOARD_KEPT_REG;
    LL_PWR_DisableBkUpAccess();
}

uint16_t gate_test_board_get_kept(
    void)
{
    return (uint16_t) GATE_TEST_BOARD_KEPT_REG;
}

void gate_test_board_set_regions(
    void *stage,
    uint32_t size)
{
    (void) size;
    __DSB();
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(GATE_TEST_BOARD_REGION_TIMER, TIM9_BASE),
        ARM_MPU_RASR(1, ARM_MPU_AP_FULL, 0, 1, 0, 1, 0, ARM_MPU_REGION_SIZE_1KB));
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(GATE_TEST_BOARD_REGION_STAGE, (uint32_t) stage),
        ARM_MPU_RASR(1, ARM_MPU_AP_FULL, 1, 0, 0, 0, 0, ARM_MPU_REGION_SIZE_8KB));
    /* As in platform.c, but for the access. The region for the flash is there already */
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(GATE_TEST_BOARD_REGION_RAM, RAMDTCM_BASE),
        ARM_MPU_RASR(0, ARM_MPU_AP_URO, 1, 0, 0, 0, 0, ARM_MPU_REGION_SIZE_512KB));
    __DSB();
    __ISB();
}

void gate_test_board_timer_init(
    void)
{
    TIM9->CR1 = TIM_CR1_URS;
    TIM9->PSC = 0;
    TIM9->ARR = 0xffff;
    TIM9->EGR = TIM_EGR_UG;
    TIM9->SR = 0;
    TIM9->DIER = TIM_DIER_UIE;
}

void gate_test_board_timer_set(
    uint32_t ticks)
{
    TIM9->CR1 = TIM_CR1_URS;
    TIM9->CNT = 0xffff - ticks;
    TIM9->SR = 0;
    TIM9->DIER = TIM_DIER_UIE;
    __DSB();
}

void gate_test_board_timer_run(
    void)
{
    TIM9->DIER = 0;
    TIM9->CR1 = TIM_CR1_URS | TIM_CR1_CEN;
}

uint32_t gate_test_board_timer_take(
    void)
{
    /* The counter runs on after the overflow */
    const uint32_t ticks = TIM9->CNT;

    TIM9->CR1 = TIM_CR1_URS;
    TIM9->SR = 0;
    __DSB();
    return ticks;
}

void gate_test_board_stop_interrupts(
    void)
{
    SysTick->CTRL &= ~SysTick_CTRL_TICKINT_Msk;
    NVIC_DisableIRQ(TIM7_IRQn);
}
