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
 * The platform of the native target: nodeflight as a process on the build
 * machine, on the POSIX port of FreeRTOS.
 *
 * There is no flash: the internal disk, the region __l1conf_start to
 * __l1conf_end of native.ld, is loaded from the image file that the
 * environment variable NODEFLIGHT_L1CONF names. Without it, the region stays
 * empty: the configuration fails to load, and the main task stops.
 */

#include "core/platform.h"

#include "core/log.h"
#include "integration/rtos.h"
#include "simulation/sim_batch.h"

#include "FreeRTOS.h"
#include "task.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

#define L1CONF_ENV "NODEFLIGHT_L1CONF"

/* Room for the command line of platform_reset() */
#define PLATFORM_CMDLINE_SIZE 4096
#define PLATFORM_ARGS_MAX     64

/* Room for the time, the task name and the text of a line of the log */
#define PLATFORM_LOG_LINE_SIZE (64 + LOG_MAX_LEN)

/* The internal disk, defined by native.ld. Read-only for the rest of the core */
extern uint8_t __l1conf_start[];
extern uint8_t __l1conf_end[];

static void platform_l1conf_load(void);

static void platform_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage);

void platform_init(
    void)
{
    platform_l1conf_load();
    sim_batch_init();
}

void platform_post_init(
    void)
{
    static log_output_t output;

    log_register(&output, platform_log_handler, NULL);
}

/* No watchdog: a busy host can stop a process for longer than its time. Weak: a unit test counts the calls */
__attribute__((weak)) void platform_watchdog_feed(
    void)
{
}

/**
 * Writes a line of the log to the standard output, in the format of the module stdout
 */
static void platform_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    char line[PLATFORM_LOG_LINE_SIZE];
    unsigned long ms = tick;
    int len;

    len = snprintf(
        line,
        sizeof(line),
        "%3lu:%02lu:%02lu.%03lu  %-16s: %s\n",
        ms / 3600000,
        ms / 60000 % 60,
        ms / 1000 % 60,
        ms % 1000,
        rtos_task_name(task),
        message);
    /* Not printf(): a task switch in it would leave stdout locked. The tick, a signal, can interrupt write() */
    while (write(STDOUT_FILENO, line, (size_t) len) < 0 && errno == EINTR) {
    }
}

/**
 * Load the image of the internal disk from the file named by NODEFLIGHT_L1CONF
 *
 * Exits the process if the file cannot be read, or is larger than the region.
 */
static void platform_l1conf_load(
    void)
{
    const char *path;
    size_t size;
    size_t len;
    FILE *f;

    size = (size_t) (__l1conf_end - __l1conf_start);

    path = getenv(L1CONF_ENV);
    if (path == NULL) {
        fprintf(stderr, "[config error]: Missing environment variable %s, internal disk empty\n", L1CONF_ENV);
        return;
    }

    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "[io error]: Cannot open l1conf image %s: %s\n", path, strerror(errno));
        exit(EXIT_FAILURE);
    }

    len = fread(__l1conf_start, 1, size, f);
    if (ferror(f)) {
        fprintf(stderr, "[io error]: Cannot read l1conf image %s: %s\n", path, strerror(errno));
        fclose(f);
        exit(EXIT_FAILURE);
    }
    if (len == size && fgetc(f) != EOF) {
        fprintf(stderr, "[io error]: Invalid l1conf image %s, larger than %zu bytes\n", path, size);
        fclose(f);
        exit(EXIT_FAILURE);
    }
    fclose(f);
}

uint32_t platform_random_get(
    void)
{
    uint32_t value;
    ssize_t len;

    do {
        len = getrandom(&value, sizeof(value), 0);
    } while (len < 0 && errno == EINTR);

    if (len != sizeof(value)) {
        fprintf(stderr, "[io error]: Cannot read random number: %s\n", strerror(errno));
        abort();
    }
    return value;
}

uint8_t platform_get_chip_id(
    const uint8_t **id)
{
    /* A process has no chip; the ID is empty, which NFCP STATE GET_CHIP_ID allows */
    *id = (const uint8_t *) "";
    return 0;
}

/* Weak: the unit tests of NFCP and of the start have their own. A process has no reset to tell the cause of */
__attribute__((weak)) platform_reset_cause_t platform_get_reset_cause(
    void)
{
    return PLATFORM_RESET_UNKNOWN;
}

/**
 * Executes the program again, with the arguments and the environment it was started with, in the same process
 *
 * The arguments come from /proc/self/cmdline, as main() of the native target takes none. Exits the process if it
 * cannot execute.
 */
void platform_reset(
    void)
{
    static char cmdline[PLATFORM_CMDLINE_SIZE];
    static char *argv[PLATFORM_ARGS_MAX + 1];
    sigset_t all;
    ssize_t len = -1;
    ssize_t i;
    int argc = 0;
    int fd;

    fd = open("/proc/self/cmdline", O_RDONLY);
    if (fd >= 0) {
        len = read(fd, cmdline, sizeof(cmdline) - 1);
        close(fd);
    }
    if (len <= 0) {
        fprintf(stderr, "[io error]: Cannot read /proc/self/cmdline: %s\n", strerror(errno));
        exit(EXIT_FAILURE);
    }
    /* Each argument ends with a 0x00 */
    cmdline[len] = '\0';
    for (i = 0; i < len && argc < PLATFORM_ARGS_MAX; i += (ssize_t) strlen(&cmdline[i]) + 1) {
        argv[argc++] = &cmdline[i];
    }
    argv[argc] = NULL;

    fflush(stdout);
    fflush(stderr);
    /*
     * The tick of the POSIX port is SIGALRM, whose handler execv() resets to the default, which ends the process:
     * blocked, a pending tick waits for the handler of the new program. The mask is inherited, and FreeRTOS sets its
     * own at start.
     */
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, NULL);
    execv("/proc/self/exe", argv);
    fprintf(stderr, "[os error]: Cannot execute /proc/self/exe: %s\n", strerror(errno));
    exit(EXIT_FAILURE);
}

/* Weak, both: the unit test of NFCP has its own, to check the way into a boot loader */
__attribute__((weak)) bool platform_has_bootloader(
    void)
{
    return false;
}

__attribute__((weak)) void platform_reset_bootloader(
    void)
{
    platform_reset();
}

/**
 * Idle hook of FreeRTOS: sleep until the next tick
 *
 * Without it the idle task keeps a core of the host busy. The tick of the
 * POSIX port is a signal to the running thread, which ends pause().
 */
void vApplicationIdleHook(
    void)
{
    pause();
}
