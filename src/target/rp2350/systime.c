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

#include "systime.h"

#include "hardware/resets.h"
#include "hardware/structs/timer.h"

/*
 * TIMER0 counts the 1 us ticks that platform_init() starts (datasheet 12.8, page 1094). The reset sets it to 0. It
 * stops while a debugger halts the core (DBGPAUSE, page 1103).
 */
void systime_init(
    void)
{
    reset_unreset_block_num_wait_blocking(RESET_TIMER0);
}

uint64_t systime_get_us(
    void)
{
    uint32_t high;
    uint32_t low;

    /* The raw registers: a read of TIMELR latches TIMEHR (datasheet 12.8, page 1095) */
    do {
        high = timer0_hw->timerawh;
        low = timer0_hw->timerawl;
    } while (timer0_hw->timerawh != high);

    return (uint64_t) high << 32 | low;
}
