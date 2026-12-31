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

#pragma once

/**
 * Tags the definition of a function that runs in each run of a schedule, for the RAM for code of a chip that has one:
 *
 *     FAST_CODE void sc_trigger(
 *
 * cortex_m.ld collects the sections. Elsewhere, the function is normal code. Each function gets a section of its own, by
 * its line, so that the linker still drops an unused one.
 *
 * Not for a function that runs before main(), when the code is not in the RAM yet. The RAM has 8 KiB on the STM32F7.
 */
#define FAST_CODE __attribute__((section(FAST_CODE_SECTION(__LINE__))))

#define FAST_CODE_SECTION(_line)  FAST_CODE_SECTION_(_line)
#define FAST_CODE_SECTION_(_line) ".text.fast." #_line
