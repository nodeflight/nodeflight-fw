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

#include "core/fault.h"

#include "core/config.h"
#include "integration/rtos.h"
#include "integration/stage.h"

#include <stdint.h>

typedef struct fault_handler_s {
    void (*func)(void *storage);
    void *storage;
} fault_handler_t;

static fault_handler_t fault_handlers[FAULT_HANDLERS_MAX];

/* Volatile: a fault leaves the code at any point, and the next run reads them again */
static volatile uint8_t fault_handlers_count = 0;
static volatile uint8_t fault_handlers_called = 0;

int fault_register_handler(
    void (*handler)(void *storage),
    void *storage)
{
    uint8_t count = fault_handlers_count;

    RTOS_ASSERT(stage_get_by_address(storage) == 0);
    if (count >= FAULT_HANDLERS_MAX) {
        cf_error("Fault handlers >%d", FAULT_HANDLERS_MAX);
        return -1;
    }
    fault_handlers[count].func = handler;
    fault_handlers[count].storage = storage;
    /* A fault in between finds complete entries only */
    rtos_compiler_barrier();
    fault_handlers_count = count + 1;
    return 0;
}

void fault_run_handlers(
    void)
{
    /* The limit of the array too: the count may be what is broken */
    while (fault_handlers_called < fault_handlers_count && fault_handlers_called < FAULT_HANDLERS_MAX) {
        const fault_handler_t *handler = &fault_handlers[fault_handlers_called];

        /* Before the call, so the run after a fault in this handler goes on with the next */
        fault_handlers_called++;
        handler->func(handler->storage);
    }
}
