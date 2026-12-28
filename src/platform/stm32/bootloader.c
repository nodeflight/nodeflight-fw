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
 * The boot loader in the ROM of the chip. The device enters it over a reset: a marker in a backup register, which a
 * system reset keeps, makes the first code after the reset jump into the ROM. The clocks, the interrupts and the
 * peripherals are then in their reset state, as the ROM expects (AN2606 rev 71, 4.1, page 37).
 */

#include "stm32.h"

#include "platform/platform.h"

/* The last backup register: other firmware uses the first ones, and its values survive a change of the firmware */
#define BOOTLOADER_MARKER_REG RTC->BKP19R
#define BOOTLOADER_MARKER     UINT32_C(0x5b0d9e36)

/* The bus clocks that the backup registers need; the F72x and the F76x can turn that of the RTC off */
#if defined(RCC_APB1ENR_RTCEN)
#define BOOTLOADER_MARKER_CLOCKS (RCC_APB1ENR_PWREN | RCC_APB1ENR_RTCEN)
#else
#define BOOTLOADER_MARKER_CLOCKS RCC_APB1ENR_PWREN
#endif

static void bootloader_marker_write(
    uint32_t value)
{
    LL_PWR_EnableBkUpAccess();
    /* Until the read shows the bit, the write protection still holds */
    while (!LL_PWR_IsEnabledBkUpAccess()) {
    }
    BOOTLOADER_MARKER_REG = value;
    /* The read waits for the write, which is slower than the reset that follows */
    (void) BOOTLOADER_MARKER_REG;
    LL_PWR_DisableBkUpAccess();
}

/**
 * Returns true if the marker is set, and clears it: a power cycle or a reset leaves the boot loader
 */
static bool bootloader_marker_take(
    void)
{
    uint32_t clocks = RCC->APB1ENR;
    bool found;

    RCC->APB1ENR = clocks | BOOTLOADER_MARKER_CLOCKS;
    __DSB();
    found = BOOTLOADER_MARKER_REG == BOOTLOADER_MARKER;
    if (found) {
        bootloader_marker_write(0);
    }
    RCC->APB1ENR = clocks;
    __DSB();
    return found;
}

static __attribute__((noreturn)) void bootloader_jump(
    void)
{
    const uint32_t *vectors = (const uint32_t *) STM32_BOOTLOADER_ADDRESS;

    stm32_bootloader_map();
    __DSB();
    __ISB();
    /* In one statement: the compiler must not use the stack in between */
    asm volatile("msr msp, %0\n\tbx %1" : : "r"(vectors[0]), "r"(vectors[1]));
    __builtin_unreachable();
}

/*
 * Runs before main(), so before the clocks change and before FreeRTOS, which can leave interrupts masked
 */
static __attribute__((constructor)) void bootloader_start(
    void)
{
    /*
     * The ROM starts a written firmware without a reset, with its own clocks (AN3156 rev 19, 5.5). The clock setup
     * needs those of a reset, which has the PLL off, so this happens only once.
     */
    if ((RCC->CR & RCC_CR_PLLON) || (RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_HSI) {
        NVIC_SystemReset();
    }
    if (bootloader_marker_take()) {
        bootloader_jump();
    }
}

bool platform_has_bootloader(
    void)
{
    return stm32_has_bootloader();
}

void platform_reset_bootloader(
    void)
{
    /* Also called during the clock setup, before platform_init() enables all bus clocks */
    RCC->APB1ENR |= BOOTLOADER_MARKER_CLOCKS;
    __DSB();
    bootloader_marker_write(BOOTLOADER_MARKER);
    NVIC_SystemReset();
}
