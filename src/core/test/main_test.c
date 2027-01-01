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
 * Checks the start after a reset by the watchdog: main_task() starts no stage of a configuration that it starts after
 * another reset, and the watchdog is fed all the same. Each start is a process of its own, as main_task() runs once.
 */

#include "core/identity.h"
#include "core/main.h"
#include "core/platform.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* Longest wait for the end of the load */
#define MAIN_TEST_LIMIT_TICKS 5000

/* The internal disk, which disk_int.c reads (native.ld) */
extern uint8_t __l1conf_start[];
extern uint8_t __l1conf_end[];

static platform_reset_cause_t main_test_cause;
static volatile int main_test_feeds;
/* The exit status of the process with the other start */
static int main_test_other_status;

platform_reset_cause_t platform_get_reset_cause(
    void)
{
    return main_test_cause;
}

void platform_watchdog_feed(
    void)
{
    main_test_feeds++;
}

static int main_test_get_sector_count(
    void *storage,
    uint32_t *count)
{
    *count = (uint32_t) (__l1conf_end - __l1conf_start) / FF_MAX_SS;
    return 0;
}

/**
 * Writes a configuration with one stage to the internal disk
 */
static bool main_test_write_disk(
    void)
{
    static const disk_driver_t driver = {
        .read_only = false,
        .initialize = test_disk_initialize,
        .is_ready = test_disk_is_ready,
        .read = test_disk_read,
        .write = test_disk_write,
        .sync = test_disk_sync,
        .get_sector_count = main_test_get_sector_count,
    };
    static BYTE work[FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_FAT};
    const char config[] = "begin a 0.1\nend a\n";

    disk_access_init();
    return disk_access_register(&driver, "int", __l1conf_start) == 0 &&
           f_mkfs("/int", &parm, work, sizeof(work)) == FR_OK &&
           test_disk_file("/int/boot.nfnet", config, strlen(config)) == 0;
}

/**
 * Runs main_task() until the end of the load
 */
static bool main_test_start(
    void)
{
    int i;

    RTOS_TASK_SYSTEM(MAIN, NULL, main_task, NULL);
    for (i = 0; i < MAIN_TEST_LIMIT_TICKS && identity_get_load_state() == IDENTITY_LOAD_RUNNING; i++) {
        rtos_delay(1);
    }
    return identity_get_load_state() != IDENTITY_LOAD_RUNNING;
}

TEST main_test_other_reset(
    void)
{
    ASSERT(WIFEXITED(main_test_other_status));
    ASSERT_EQ(EXIT_SUCCESS, WEXITSTATUS(main_test_other_status));
    PASS();
}

/* @verifies nffwplt-flt-7@1 */
TEST main_test_watchdog_reset(
    void)
{
    int feeds;

    ASSERT(main_test_start());
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Watchdog reset", identity_get_load_reason());

    feeds = main_test_feeds;
    rtos_delay(rtos_ms_to_ticks(200));
    ASSERT(main_test_feeds > feeds);
    ASSERT_EQ(0, identity_get_stages_started());
    PASS();
}

SUITE(main_suite)
{
    RUN_TEST(main_test_other_reset);
    RUN_TEST(main_test_watchdog_reset);
}

GREATEST_MAIN_DEFS();

static void main_test_task(
    void *storage)
{
    if (!main_test_write_disk()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    if (main_test_cause != PLATFORM_RESET_WATCHDOG) {
        exit(
            main_test_start() && identity_get_load_state() == IDENTITY_LOAD_COMPLETE &&
                    identity_get_stages_started() == 1
                ? EXIT_SUCCESS
                : EXIT_FAILURE);
    }
    RUN_SUITE(main_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    pid_t other;

    GREATEST_MAIN_BEGIN();

    /* Before the scheduler, which has threads */
    other = fork();
    main_test_cause = (other == 0) ? PLATFORM_RESET_SOFTWARE : PLATFORM_RESET_WATCHDOG;
    if (other != 0 && waitpid(other, &main_test_other_status, 0) != other) {
        fprintf(stderr, "[test error]: Cannot start process\n");
        return EXIT_FAILURE;
    }

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, main_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
