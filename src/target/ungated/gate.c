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
 * The part of integration/gate.h for a target without protection. Its calls are direct, so gate_enter() has no caller.
 */

#include "integration/gate.h"

#include "integration/rtos.h"

#include <stddef.h>

int gate_enable(
    const gate_function_t *functions,
    uint32_t count)
{
    (void) functions;
    (void) count;
    return -1;
}

int gate_create(
    gate_t **gate,
    const StackType_t *stack,
    uint16_t stack_words)
{
    (void) stack;
    (void) stack_words;
    *gate = NULL;
    return 0;
}

void gate_attach(
    StaticTask_t *tcb,
    gate_t *gate)
{
    (void) tcb;
    (void) gate;
}

uint64_t gate_enter(
    uintptr_t arg0,
    uintptr_t arg1,
    uintptr_t arg2,
    uintptr_t arg3,
    uint32_t number)
{
    (void) arg0;
    (void) arg1;
    (void) arg2;
    (void) arg3;
    (void) number;
    RTOS_ASSERT(false);
    return 0;
}
