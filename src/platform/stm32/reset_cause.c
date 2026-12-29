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
 * The reset flags are the same on all STM32F4 and F7 (RM0385 rev 9, 5.3.21, page 187; RM0431 rev 5, page 182; RM0410
 * rev 5, pages 207-208; RM0390 rev 9, page 160; RM0383 rev 4, page 132; RM0090 rev 23, pages 202 and 262).
 */

#include "platform/stm32/reset_cause.h"

#include "stm32.h"

#include "platform/platform.h"

static platform_reset_cause_t reset_cause;

static platform_reset_cause_t reset_cause_decode(
    uint32_t csr)
{
    /*
     * One reset sets several flags: a power-on sets that of the brown-out too, and every internal reset pulls the NRST
     * pin low (RM0385 rev 9, 5.1.2, pages 133-134). So the order matters, and the pin comes last.
     */
    if (csr & RCC_CSR_PORRSTF) {
        return PLATFORM_RESET_POWER_ON;
    }
    if (csr & RCC_CSR_BORRSTF) {
        return PLATFORM_RESET_BROWN_OUT;
    }
    if (csr & (RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF)) {
        return PLATFORM_RESET_WATCHDOG;
    }
    if (csr & RCC_CSR_SFTRSTF) {
        return PLATFORM_RESET_SOFTWARE;
    }
    if ((csr & (RCC_CSR_PINRSTF | RCC_CSR_LPWRRSTF)) == RCC_CSR_PINRSTF) {
        return PLATFORM_RESET_PIN;
    }
    return PLATFORM_RESET_UNKNOWN;
}

void reset_cause_init(
    void)
{
    reset_cause = reset_cause_decode(RCC->CSR);
    RCC->CSR |= RCC_CSR_RMVF;
}

platform_reset_cause_t platform_get_reset_cause(
    void)
{
    return reset_cause;
}
