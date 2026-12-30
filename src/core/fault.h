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
 * Handlers that the firmware can hold, over all modules
 */
#define FAULT_HANDLERS_MAX 16

/**
 * Registers the handler of a module that needs a safe state when the firmware halts
 *
 * The module decides what its safe state is. Called from the init function of the module, when the hardware that the
 * handler uses is configured. The handler stays, also when the stage of the module fails later.
 *
 * The handler runs after a fault or a failed assert, on a stack of its own, with interrupts masked, and no task runs
 * after it. The kernel, the heap and the data of other modules may be broken. So a handler:
 *
 * - calls no function of the kernel, takes no lock, allocates nothing and writes no log
 * - waits for no interrupt and no task, and ends in a bounded time, as the next handlers wait for it
 * - uses less than 300 bytes of stack
 * - writes registers rather than memory that an interrupt handler or a task would pass on
 *
 * A fault in a handler ends that handler only: the next ones still run.
 *
 * @param storage kernel memory or static memory, such as the interface that if_pwm_get() returns; asserted. Not the
 *                storage of the module: the fault can be another module of the stage that overwrote it
 * @return 0, or -1 after reporting the reason with cf_error()
 */
__attribute__((warn_unused_result)) int fault_register_handler(
    void (*handler)(void *storage),
    void *storage);

/**
 * Calls each registered handler that has not been called yet, in the order of registration
 *
 * For the fault handlers of the platform, which call it again after a fault in a handler. No handler runs twice.
 */
void fault_run_handlers(void);
