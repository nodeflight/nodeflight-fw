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

#include <stdint.h>

#include "integration/rtos_time.h"

/*
 * platform.c. Declared here instead of included from RP2350.h: TinyUSB includes this file beside hardware/sync.h of the
 * Pico SDK, which defines __dmb() and others that arm_acle.h, included by CMSIS, declares differently.
 */
extern uint32_t SystemCoreClock;

#define configUSE_PREEMPTION                    1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configUSE_TICKLESS_IDLE                 0
#define configCPU_CLOCK_HZ                      SystemCoreClock
#define configTICK_RATE_HZ                      1000
#define configMAX_PRIORITIES                    16
#define configMINIMAL_STACK_SIZE                128
#define configMAX_TASK_NAME_LEN                 32
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_TASK_NOTIFICATIONS            1
/* One notification per waiter kind: RTOS_NOTIFY_COUNT of integration/rtos.h, which checks the value */
#define configTASK_NOTIFICATION_ARRAY_ENTRIES 4
#define configUSE_MUTEXES                     1
#define configUSE_RECURSIVE_MUTEXES           1
#define configUSE_COUNTING_SEMAPHORES         0
#define configQUEUE_REGISTRY_SIZE             10
#define configUSE_QUEUE_SETS                  0
#define configUSE_TIME_SLICING                0
#define configUSE_NEWLIB_REENTRANT            0
#define configENABLE_BACKWARD_COMPATIBILITY   0
#define configSTACK_DEPTH_TYPE                uint16_t
#define configMESSAGE_BUFFER_LENGTH_TYPE      size_t

/* Thread local storage */
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS 1
#define THREAD_LOCAL_STORAGE_TIMESTAT_IDX       0

/* Memory allocation related definitions. */
/* The kernel has the memory of its own tasks, and TinyUSB that of its queues */
#define configSUPPORT_STATIC_ALLOCATION     1
#define configKERNEL_PROVIDED_STATIC_MEMORY 1
#define configSUPPORT_DYNAMIC_ALLOCATION    1
#define configTOTAL_HEAP_SIZE               10240
#define configAPPLICATION_ALLOCATED_HEAP    1

/* Hook function related definitions. */
#define configUSE_IDLE_HOOK                0
#define configUSE_TICK_HOOK                0
#define configCHECK_FOR_STACK_OVERFLOW     1
#define configUSE_MALLOC_FAILED_HOOK       0
#define configUSE_DAEMON_TASK_STARTUP_HOOK 0

/* Run time and task stats gathering related definitions. */
#define configGENERATE_RUN_TIME_STATS        1
#define configUSE_TRACE_FACILITY             1
#define configUSE_STATS_FORMATTING_FUNCTIONS 0
/* The type of rtos_time_us() */
#define configRUN_TIME_COUNTER_TYPE uint32_t

#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() \
    do {                                         \
    } while (0)
#define portGET_RUN_TIME_COUNTER_VALUE() rtos_time_us()

/* Co-routine related definitions. */
#define configUSE_CO_ROUTINES           0
#define configMAX_CO_ROUTINE_PRIORITIES 1

/* Software timer related definitions. */
#define configUSE_TIMERS              1
#define configTIMER_TASK_PRIORITY     3
#define configTIMER_QUEUE_LENGTH      10
#define configTIMER_TASK_STACK_DEPTH  configMINIMAL_STACK_SIZE
#define configTIMER_SERVICE_TASK_NAME "sys timer"
#define configIDLE_TASK_NAME          "sys idle"

/* The port of the Cortex-M33: one core, in the Secure state only, in which the bootrom enters the image */
#define configNUMBER_OF_CORES          1
#define configENABLE_FPU               1
#define configENABLE_MPU               0
#define configENABLE_TRUSTZONE         0
#define configRUN_FREERTOS_SECURE_ONLY 1

/*
 * Interrupt nesting behaviour configuration. The RP2350 has 4 priority bits (datasheet 3.7.2, page 117), in
 * the upper half of the priority: this is priority 1, as NVIC_SetPriority() counts. The port runs
 * PendSV and SysTick at the lowest priority.
 */
#define configMAX_SYSCALL_INTERRUPT_PRIORITY ((0x01UL) << (8 - 4))

/*
 * The port defines SVC_Handler, PendSV_Handler and SysTick_Handler, the names in the vector table (startup.c). It
 * checks the first two when the scheduler starts.
 */
#define configCHECK_HANDLER_INSTALLATION 1

/* Define to trap errors during development. */
#define configASSERT(x) \
    if ((x) == 0)       \
    asm("bkpt 255")

/* FreeRTOS MPU specific definitions. */
#define configINCLUDE_APPLICATION_DEFINED_PRIVILEGED_FUNCTIONS 0

#define INCLUDE_vTaskDelay      1
#define INCLUDE_xTaskDelayUntil 1
#define INCLUDE_vTaskSuspend    1
