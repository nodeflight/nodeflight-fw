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
 * Don't do anything special, but keeping them separate from Default_Handler will make it easier to identify the faults
 * from other unimplemented interrupts in GDB backtrace
 */
void HardFault_Handler(
    void)
{
    for (;;) {
    }
}

/*
 * An access that the MPU forbids. Enabled by ARM_MPU_Enable(); otherwise the fault escalates to a HardFault.
 */
void MemManage_Handler(
    void)
{
    for (;;) {
    }
}
