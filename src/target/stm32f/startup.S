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
 * The startup file of the vendor, with another Default_Handler: the vendor's is an endless loop, so an interrupt without
 * a handler would halt before the fault handlers of the modules run (cortex_m/fault_irq.c).
 *
 * The vendor file defines Default_Handler and its weak aliases itself, so no other definition can replace it. The macro
 * takes the place of the instruction `b` in that file, and changes the branch of the loop only.
 */
    .macro b target
    .ifc \target, Infinite_Loop
    .set startup_default_replaced, 1
    b.w HardFault_Handler
    .else
    b.n \target
    .endif
    .endm

#include STARTUP_VENDOR

    .ifndef startup_default_replaced
    .error "Missing Infinite_Loop in vendor startup file"
    .endif
