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
 * Ends the tick of the POSIX port of FreeRTOS at the start of exit()
 *
 * The port goes on with the tick, the signal SIGALRM, until the process has ended, but has given up its thread key by
 * then. Its handler then prints a message, and can wait for ever for the lock of stderr. Called at the start of the
 * scheduler, after the port has registered its own function for the exit: exit() runs the last one first.
 */
void tick_end_at_exit(void);
