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
 * Checks the line reader of core/config.c through cf_init(): NUL bytes in a line, and the limit of the
 * length of a line.
 */

#include "core/config.h"
#include "core/identity.h"
#include "core/test/test_disk.h"

#include "greatest.h"

/* f_gets() drops NUL bytes (the code page conversion of FF_STRF_ENCODE 0 has no character for them), so a line
 * of NULs reaches cf_line_too_long() as a newline, never as an empty string. The check of len > 0 there is defensive. */
TEST config_test_nul_dropped(
    void)
{
    static const char cfg[] = "s\0ch a 0\n\0\0\nsch b 1\n";

    ASSERT_EQ(0, test_disk_load(cfg, sizeof(cfg) - 1));
    PASS();
}

TEST config_test_line_limit(
    void)
{
    char cfg[600];

    memset(cfg, 'x', sizeof(cfg));
    /* 509 bytes before the newline fit; 510 do not */
    memcpy(cfg, "# ", 2);
    cfg[509] = '\n';
    ASSERT_EQ(0, test_disk_load(cfg, 510));
    cfg[509] = 'x';
    cfg[510] = '\n';
    ASSERT_EQ_FMT(-1, test_disk_load(cfg, 511), "%d");
    PASS();
}

SUITE(config_suite)
{
    RUN_TEST(config_test_nul_dropped);
    RUN_TEST(config_test_line_limit);
}

GREATEST_MAIN_DEFS();

static void config_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(config_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, config_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
