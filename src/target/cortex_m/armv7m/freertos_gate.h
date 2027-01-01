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

/*
 * The settings of FreeRTOS that gate.c needs, for FreeRTOSConfig.h of each chip with an ARMv7-M core
 */

/* The gate of a task, or NULL */
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS 1

/* gate.c has the handlers of SVCall and PendSV. The port would look for its own ones */
#define configCHECK_HANDLER_INSTALLATION 0

/*
 * The check of the kernel, for a task without a gate. The stack pointer of a task with one can be in its second stack, and
 * the task switch checks it
 */
#define configCHECK_FOR_STACK_OVERFLOW 0
#define traceTASK_SWITCHED_OUT() \
    configASSERT(                \
        pxCurrentTCB->pvThreadLocalStoragePointers[0] != NULL || pxCurrentTCB->pxTopOfStack > pxCurrentTCB->pxStack)
