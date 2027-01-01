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
 * Counts the instructions that each node executes in a run, on the computer: the processor (x86-64) stops after each
 * one of the task, and the handler counts it. Unlike a time, the count is the same on each computer, loaded or not.
 *
 * A client of the schedule stands before the first node and after each one, see test_steps_after(). A node whose run
 * does not end ends the program.
 *
 * The functions of the C library count as well, except clock_gettime(). Those of a chip are others, with other counts.
 */

#pragma once

#include "core/scheduler.h"

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <x86intrin.h>

/* Ends a run of a node that does not end itself */
#define TEST_STEPS_LIMIT 20000

/* Trap after each instruction */
#define TEST_STEPS_FLAG 0x100ULL

/* A node, and the instructions of its runs so far */
typedef struct test_steps_s {
    const char *name;
    uint32_t min;
    uint32_t max;
} test_steps_t;

static volatile uint32_t test_steps_count;

/* The kernel blocks all signals in a critical section. A blocked trap would end the program */
int pthread_sigmask(
    int how,
    const sigset_t *set,
    sigset_t *old)
{
    sigset_t left;

    if (set != NULL) {
        left = *set;
        if (how != SIG_UNBLOCK) {
            sigdelset(&left, SIGTRAP);
        }
        set = &left;
    }
    return syscall(SYS_rt_sigprocmask, how, set, old, _NSIG / 8) == 0 ? 0 : -1;
}

/* Not counted: the function of the C library starts over when the kernel updates its clock meanwhile */
int clock_gettime(
    clockid_t clock,
    struct timespec *time)
{
    unsigned long long flags = __readeflags();
    int result;

    __writeeflags(flags & ~TEST_STEPS_FLAG);
    result = syscall(SYS_clock_gettime, clock, time);
    __writeeflags(flags);
    return result;
}

static void test_steps_trap(
    int number)
{
    static const char message[] = "[test error]: Run of node does not end\n";

    if (++test_steps_count > TEST_STEPS_LIMIT) {
        (void) !write(STDERR_FILENO, message, sizeof(message) - 1);
        _exit(EXIT_FAILURE);
    }
}

static void test_steps_client_init(
    float period_sec,
    void *storage)
{
}

/* Ends the count of the node before, and starts that of the next one */
static void test_steps_client_run(
    void *storage)
{
    test_steps_t *node = storage;

    __writeeflags(__readeflags() & ~TEST_STEPS_FLAG);
    if (node->name != NULL) {
        if (test_steps_count < node->min) {
            node->min = test_steps_count;
        }
        if (test_steps_count > node->max) {
            node->max = test_steps_count;
        }
    }
    test_steps_count = 0;
    __writeeflags(__readeflags() | TEST_STEPS_FLAG);
}

static void test_steps_end(
    model_time_t start,
    void *storage)
{
    __writeeflags(__readeflags() & ~TEST_STEPS_FLAG);
}

/**
 * Counts from here on in each run of the schedule, before the first node registers
 */
static inline int test_steps_start(
    sc_t *sched)
{
    static test_steps_t none;
    static sc_tap_t tap = {.run = test_steps_end};
    struct sigaction action = {.sa_handler = test_steps_trap};

    if (sigaction(SIGTRAP, &action, NULL) < 0) {
        return -1;
    }
    sc_add_tap(sched, &tap);
    return sc_register_client(sched, test_steps_client_init, test_steps_client_run, &none);
}

/**
 * Gives the count of the node that has registered last
 */
static inline int test_steps_after(
    sc_t *sched,
    test_steps_t *node,
    const char *name)
{
    *node = (test_steps_t) {.name = name, .min = UINT32_MAX};
    return sc_register_client(sched, test_steps_client_init, test_steps_client_run, node);
}
