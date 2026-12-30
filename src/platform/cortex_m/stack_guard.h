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
 * An MPU region without access, directly below the main stack: an overflow in an interrupt ends in MemManage or
 * HardFault. ARMv7-M has no limit register for the stack, and a bus fault is no replacement: below the RAM, the STM32F7
 * drops writes and reads ones. For the chips of linker/cortex_m.ld.
 *
 * The MPU checks the store of an exception frame too. Without a frame, the core still enters the handler (DDI 0403E.e,
 * B1.5.11, page B1-547), and fault_irq.c sets a stack of its own first.
 *
 * Include it after the CMSIS header of the chip, which differs between the families.
 */

#ifndef PLATFORM_CORTEX_M_STACK_GUARD_H_
#define PLATFORM_CORTEX_M_STACK_GUARD_H_

#include <stdint.h>

/* The last of the 8 regions, which wins over the others (DDI 0403E.e, B3.5.3, page B3-633) */
#define STACK_GUARD_REGION 7

/* Set by the linker script: 8 KiB below the main stack. A single step of the stack pointer is less than the main stack. */
extern uint8_t __stack_guard_start[];

/**
 * Sets the region. Between ARM_MPU_Disable() and ARM_MPU_Enable(), which needs MPU_CTRL_PRIVDEFENA_Msk.
 */
static inline void stack_guard_set(
    void)
{
    ARM_MPU_SetRegion(
        ARM_MPU_RBAR(STACK_GUARD_REGION, (uint32_t) __stack_guard_start),
        ARM_MPU_RASR(1, ARM_MPU_AP_NONE, 0, 0, 0, 0, 0, ARM_MPU_REGION_SIZE_8KB));
}

/**
 * Sets the region and enables the MPU, for a chip that uses no other region. The default memory map stays elsewhere.
 */
static inline void stack_guard_enable(
    void)
{
    ARM_MPU_Disable();
    stack_guard_set();
    ARM_MPU_Enable(MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_HFNMIENA_Msk);
}

#endif /* PLATFORM_CORTEX_M_STACK_GUARD_H_ */
