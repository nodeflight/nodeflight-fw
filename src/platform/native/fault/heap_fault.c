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

#include "platform/native/fault/heap_fault.h"

#include <stddef.h>
#include <stdlib.h>

/* Called with the scheduler suspended (heap_alloc()), so the counts need no lock */
bool heap_fault_next(
    void)
{
    static unsigned long count;
    static unsigned long first;
    const char *text;

    if (count == 0) {
        text = getenv("NODEFLIGHT_FAULT_ALLOC");
        first = (text != NULL) ? strtoul(text, NULL, 10) : 0;
    }
    count++;
    return first != 0 && count >= first;
}
