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

#include "target/stm32f/backup.h"

/* The F72x and the F76x can turn the bus clock of the RTC off */
#if defined(RCC_APB1ENR_RTCEN)
#define BACKUP_CLOCKS (RCC_APB1ENR_PWREN | RCC_APB1ENR_RTCEN)
#else
#define BACKUP_CLOCKS RCC_APB1ENR_PWREN
#endif

uint32_t backup_get(
    const volatile uint32_t *reg)
{
    uint32_t clocks = RCC->APB1ENR;
    uint32_t value;

    RCC->APB1ENR = clocks | BACKUP_CLOCKS;
    __DSB();
    value = *reg;
    RCC->APB1ENR = clocks;
    __DSB();
    return value;
}

void backup_set(
    volatile uint32_t *reg,
    uint32_t value)
{
    uint32_t clocks = RCC->APB1ENR;

    RCC->APB1ENR = clocks | BACKUP_CLOCKS;
    __DSB();
    LL_PWR_EnableBkUpAccess();
    /* Until the read shows the bit, the write protection still holds */
    while (!LL_PWR_IsEnabledBkUpAccess()) {
    }
    *reg = value;
    /* The read waits for the write, which is slower than a reset that follows */
    (void) *reg;
    LL_PWR_DisableBkUpAccess();
    RCC->APB1ENR = clocks;
    __DSB();
}
