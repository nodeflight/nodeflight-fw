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

#include "FreeRTOS.h"

#include "gate_port.h"

#include <stdint.h>

/**
 * Calls from a task of a stage into the kernel
 *
 * With the protection on, a task of a stage runs without the rights of the kernel, on a stack in the memory of its stage.
 * gate_call() is its only way into the kernel: it runs a function of a table with the rights of the kernel, on a second
 * stack of the task in kernel memory, and takes the rights away at the end.
 *
 * Each call is two functions, here for a call named x:
 *
 *   x()         for every caller. Goes to x_kernel() directly with the rights of the kernel, and by gate_call() without
 *   x_kernel()  does the work. Code of the kernel may call it directly
 *
 * x_kernel() can write to any memory, so it uses what a stage gives in two ways only: a handle by kernel_object_get(),
 * which checks it, and an address by integration/task_memory.h. An interrupt must not call gate_call().
 *
 * The target provides:
 *
 *   gate_has_kernel_rights()                    in its header gate_port.h, inline as each call starts with it
 *   gate_enter(), gate_enable(), gate_create(), gate_attach()
 *   the functions of integration/task_memory.h
 *
 * A target without protection always has the rights of the kernel, so its calls are direct.
 */

/** The calls of the firmware. Any other function of the kernel that writes to its memory is a fault without its rights */
typedef enum gate_number_e {
    GATE_RTOS_DELAY,
    GATE_RTOS_TASK_NOTIFY_TAKE,
    GATE_SC_TRIGGER_HANDLE,
    GATE_SC_WAIT_RUN,
    GATE_SC_NEXT_RUN,
    GATE_LOG_SEND_LINE,
    GATE_IF_GPIO_SET_VALUE,
    GATE_IF_GPIO_GET_VALUE,
    GATE_IF_SERIAL_RX_READ,
    GATE_IF_PWM_SET_WIDTH,
    GATE_IF_PWM_SEND,
    GATE_IF_PWM_RECEIVE,
    GATE_IF_SPI_CONFIGURE,
    GATE_IF_SPI_TRANSFER_ARGS,
    GATE_COUNT
} gate_number_t;

/** An x_kernel(), cast: it has at most four arguments of one word, and a result of at most two */
typedef void (*gate_function_t)(void);

/** The functions of the calls, by gate_number_t (core/gate_functions.c) */
extern const gate_function_t gate_functions[GATE_COUNT];

/** The second stack of one task, and the limits of both stacks */
typedef struct gate_s gate_t;

/**
 * Switches the protection on for the tasks of all stages. Only main_task() (core/main.c) may call it, once and before it
 * loads the first stage: a task that exists already keeps the rights of the kernel. Without the call, it stays off
 *
 * @param functions the functions of the calls by their number, in memory that no stage writes to. NULL is no call
 * @return 0, or -1 if the target has no protection
 */
__attribute__((warn_unused_result)) int gate_enable(
    const gate_function_t *functions,
    uint32_t count);

/**
 * Allocates the gate of a task of a stage
 *
 * @param gate receives the gate, or NULL while the protection is off
 * @param stack the stack of the task
 * @return 0, or -1 after reporting it as rtos_alloc()
 */
__attribute__((warn_unused_result)) int gate_create(
    gate_t **gate,
    const StackType_t *stack,
    uint16_t stack_words);

/**
 * Gives a gate to its task, before the task runs for the first time. A task without one keeps the rights of the kernel
 */
void gate_attach(
    StaticTask_t *tcb,
    gate_t *gate);

/**
 * Runs a function of the table with the rights of the kernel, for gate_call(). The number is last, so that the arguments
 * are in the registers in which the function takes them
 *
 * Halts for a number without a function, and for a caller that is not a task with a gate.
 */
uint64_t gate_enter(
    uintptr_t arg0,
    uintptr_t arg1,
    uintptr_t arg2,
    uintptr_t arg3,
    uint32_t number);

/**
 * Makes a call from a task without the rights of the kernel
 *
 * @param number gate_number_t
 * @return the result of the function. Without meaning for one that returns nothing
 */
static inline uint64_t gate_call(
    uint32_t number,
    uintptr_t arg0,
    uintptr_t arg1,
    uintptr_t arg2,
    uintptr_t arg3)
{
    return gate_enter(arg0, arg1, arg2, arg3, number);
}
