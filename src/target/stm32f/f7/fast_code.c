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

#include <stdint.h>

/* target/cortex_m/linker/cortex_m.ld */
extern uint32_t __fast_code_start[];
extern uint32_t __fast_code_end[];
extern const uint32_t __fast_code_load[];

/*
 * Copies the code of .text.fast.* from the flash to the RAM for code. Runs before main(), while no interrupt is enabled
 * that could use this code. The fault handlers stay in the flash, since a fault can come earlier.
 */
static __attribute__((constructor)) void fast_code_init(
    void)
{
    const volatile uint32_t *from = __fast_code_load;

    for (volatile uint32_t *to = __fast_code_start; to < __fast_code_end; to++) {
        *to = *from++;
    }
    asm volatile("dsb\n"
                 "isb");
}
