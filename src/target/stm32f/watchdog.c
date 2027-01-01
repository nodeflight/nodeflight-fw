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
 * The watchdog of the platform, on the window watchdog of the chip (WWDG; RM0385 rev 9, 28.3 to 28.5, pages 896-901;
 * RM0431 rev 5, page 777; RM0410 rev 5, page 1120; RM0090 rev 23, page 711; RM0383 rev 4, page 425; RM0390 rev 9, page
 * 638).
 *
 * Its longest time, 38 to 50 ms, is too short: schedules under load can keep the feeding task waiting for longer. The
 * early wakeup interrupt, one count before the reset, extends it. It reloads the counter, and halts the firmware at the
 * WATCHDOG_MISSED_MAX-th time in a row without a feed. Where the interrupt cannot run, the chip resets.
 */

#include "target/stm32f/watchdog.h"

#include "stm32.h"

#include "core/platform.h"
#include "integration/rtos.h"

#include <stdint.h>

/* The largest value. The window keeps its reset value, the same, which allows a reload at any time */
#define WATCHDOG_RELOAD UINT32_C(0x7f)

/*
 * The interrupt comes when the counter reaches 0x40, after 63 counts of 4096 * 8 cycles of PCLK1: 38.2 ms at 54 MHz
 * (F7), 43.0 ms at 48 MHz (F411), 45.9 ms at 45 MHz (F446) and 49.2 ms at 42 MHz (F405). 13 of them are 0.50, 0.56,
 * 0.60 and 0.64 s.
 */
#define WATCHDOG_MISSED_MAX 13

/* Interrupts since the last feed */
static volatile uint8_t watchdog_missed;

void watchdog_start(
    void)
{
    /* Bit 11 of DBGMCU_APB1_FZ (RM0385 rev 9, page 1680) */
    LL_DBGMCU_APB1_GRP1_FreezePeriph(LL_DBGMCU_APB1_GRP1_WWDG_STOP);

    /* The counter also runs before the enable, which resets the chip at a value below 0x40 */
    LL_WWDG_SetPrescaler(WWDG, LL_WWDG_PRESCALER_8);
    LL_WWDG_SetCounter(WWDG, WATCHDOG_RELOAD);
    LL_WWDG_Enable(WWDG);

    LL_WWDG_ClearFlag_EWKUP(WWDG);
    LL_WWDG_EnableIT_EWKUP(WWDG);
    /* Above the interrupts that the kernel masks, so it makes no kernel call */
    NVIC_SetPriority(WWDG_IRQn, 0);
    NVIC_EnableIRQ(WWDG_IRQn);
}

/* Changes no enable bit, so a fault before watchdog_start() does not start the watchdog */
void platform_watchdog_feed(
    void)
{
    LL_WWDG_SetCounter(WWDG, WATCHDOG_RELOAD);
    watchdog_missed = 0;
}

void WWDG_IRQHandler(
    void)
{
    if (LL_WWDG_IsActiveFlag_EWKUP(WWDG)) {
        LL_WWDG_SetCounter(WWDG, WATCHDOG_RELOAD);
        LL_WWDG_ClearFlag_EWKUP(WWDG);
        watchdog_missed++;
        RTOS_ASSERT(watchdog_missed < WATCHDOG_MISSED_MAX);
    }
}
