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
 * The log of the test. It polls, so it uses no interrupt, no DMA and no task that would change the time of what the test
 * measures.
 *
 * The watchdog ends a case that hangs, also with masked interrupts. The next start then finds no result.
 */

#include "gate_test.h"

#include "tinyprintf.h"

#include <stdarg.h>

#define GATE_TEST_LOG_SIZE 200

void gate_test_log_println(
    const char *fmt,
    ...)
{
    static char line[GATE_TEST_LOG_SIZE];
    va_list ap;

    gate_test_board_feed_watchdog();
    va_start(ap, fmt);
    tfp_vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    for (const char *c = "gate-test: "; *c != '\0'; c++) {
        gate_test_board_log_write(*c);
    }
    for (const char *c = line; *c != '\0'; c++) {
        gate_test_board_log_write(*c);
    }
    gate_test_board_log_write('\r');
    gate_test_board_log_write('\n');
    gate_test_board_log_flush();
}
