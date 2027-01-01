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

#include "target/stm32f/backup.h"

#include "stm32.h"

#include "core/platform.h"

#define BOOTLOADER_MARKER UINT32_C(0x5b0d9e36)

/**
 * Returns true if the marker is set, and clears it: a power cycle or a reset leaves the boot loader
 */
static bool bootloader_marker_take(
    void)
{
    bool found = backup_get(BACKUP_BOOTLOADER) == BOOTLOADER_MARKER;

    if (found) {
        backup_set(BACKUP_BOOTLOADER, 0);
    }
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
    backup_set(BACKUP_BOOTLOADER, BOOTLOADER_MARKER);
    NVIC_SystemReset();
}
