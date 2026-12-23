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
 * main(), the entry of the firmware: starts the RTOS with the task MAIN, which runs the load sequence
 * (core/main.c). The test build leaves this file out, as each test is a program with a main() of its own
 * (core/core.pbb).
 */

#include "core/main.h"

#include "platform/platform.h"

#include "integration/rtos.h"

#include "systime.h"

int main(
    void)
{
    rtos_init();
    platform_init();
    systime_init();

    RTOS_TASK_SYSTEM(MAIN, NULL, main_task, NULL);

    rtos_start();
    return 0;
}
