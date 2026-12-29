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

#include "module/sim/sim_batch.h"
#include "module/sim/sch_sim.h"
#include "module/sim/sim.h"
#include "module/sim/sim_file_in.h"
#include "module/sim/sim_file_out.h"
#include "module/sim/sim_out.h"

#include "core/identity.h"
#include "integration/heap.h"
#include "integration/rtos.h"
#include "model_time_sim.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SIM_BATCH_ENV_IN       "NODEFLIGHT_SIM_IN"
#define SIM_BATCH_ENV_OUT      "NODEFLIGHT_SIM_OUT"
#define SIM_BATCH_ENV_DURATION "NODEFLIGHT_SIM_DURATION_US"

#define SIM_BATCH_SUFFIX ".nfrec"

typedef struct {
    uint64_t duration_us;
    /* NULL without NODEFLIGHT_SIM_OUT */
    const char *out_dir;
    /* Paths of the input records, sorted by name */
    char **in_paths;
    int in_count;
} sim_batch_t;

static void sim_batch_task(void *storage);

/**
 * Ends the process
 *
 * With every signal blocked, no tick switches to another task in between. Not exit(): its handlers take locks of the C
 * library that a suspended task may hold.
 */
static __attribute__((noreturn)) void sim_batch_exit(
    int status)
{
    sigset_t all;

    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, NULL);
    _exit(status);
}

void sim_batch_fail(
    const char *code,
    const char *fmt,
    ...)
{
    sigset_t all;
    va_list ap;

    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, NULL);
    fprintf(stderr, "[%s]: ", code);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    sim_batch_exit(EXIT_FAILURE);
}

void *sim_batch_malloc(
    size_t size)
{
    void *block = heap_alloc(size);

    if (block == NULL) {
        sim_batch_fail("memory error", "Out of memory: %zu B", size);
    }
    return memset(block, 0, size);
}

static uint64_t sim_batch_parse_duration(
    const char *text)
{
    const char *cur = text;
    uint64_t value = 0;
    uint32_t digit;

    do {
        digit = (uint32_t) *cur - '0';
        if (digit > 9 || value > (UINT64_MAX - digit) / 10) {
            sim_batch_fail("config error", "Invalid " SIM_BATCH_ENV_DURATION " %s, expected microseconds", text);
        }
        value = value * 10 + digit;
    } while (*++cur != '\0');
    return value;
}

static int sim_batch_is_record(
    const struct dirent *entry)
{
    size_t len = strlen(entry->d_name);

    return len > strlen(SIM_BATCH_SUFFIX) &&
           strcmp(&entry->d_name[len - strlen(SIM_BATCH_SUFFIX)], SIM_BATCH_SUFFIX) == 0;
}

/**
 * Finds the input records: the file path, or the records of the directory path
 */
static void sim_batch_find_inputs(
    sim_batch_t *batch,
    const char *path)
{
    struct dirent **entries;
    struct stat st;
    size_t size;
    int i;

    if (stat(path, &st) != 0) {
        sim_batch_fail("io error", "Cannot open %s: %s", path, strerror(errno));
    }
    if (!S_ISDIR(st.st_mode)) {
        batch->in_paths = sim_batch_malloc(sizeof(char *));
        batch->in_paths[0] = (char *) path;
        batch->in_count = 1;
        return;
    }
    batch->in_count = scandir(path, &entries, sim_batch_is_record, alphasort);
    if (batch->in_count < 0) {
        sim_batch_fail("io error", "Cannot read %s: %s", path, strerror(errno));
    }
    batch->in_paths = sim_batch_malloc((size_t) batch->in_count * sizeof(char *));
    for (i = 0; i < batch->in_count; i++) {
        size = strlen(path) + 1 + strlen(entries[i]->d_name) + 1;
        batch->in_paths[i] = sim_batch_malloc(size);
        snprintf(batch->in_paths[i], size, "%s/%s", path, entries[i]->d_name);
        free(entries[i]);
    }
    free(entries);
}

void sim_batch_init(
    void)
{
    const char *duration = getenv(SIM_BATCH_ENV_DURATION);
    const char *in = getenv(SIM_BATCH_ENV_IN);
    const char *out = getenv(SIM_BATCH_ENV_OUT);
    sim_batch_t *batch;

    if (duration == NULL) {
        if (in != NULL || out != NULL) {
            sim_batch_fail("config error", "Missing environment variable %s", SIM_BATCH_ENV_DURATION);
        }
        return;
    }

    /* The files are found here, as the task cannot call malloc(): a tick may suspend it while it holds the lock */
    batch = sim_batch_malloc(sizeof(sim_batch_t));
    batch->duration_us = sim_batch_parse_duration(duration);
    batch->out_dir = out;
    if (in != NULL) {
        sim_batch_find_inputs(batch, in);
    }
    if (out != NULL && mkdir(out, 0777) != 0 && errno != EEXIST) {
        sim_batch_fail("io error", "Cannot create %s: %s", out, strerror(errno));
    }
    sim_start_batch(sim_batch_task, batch);
}

/**
 * Ends the process unless the load is complete: a degraded configuration is not the one to simulate
 */
static void sim_batch_check_load(
    void)
{
    const char *reason = identity_get_load_reason();
    const char *path;
    uint32_t line = 0;

    if (reason == NULL) {
        return;
    }
    path = identity_get_load_path(&line);
    if (path != NULL) {
        sim_batch_fail("load error", "Stop at %s:%lu: %s", path, (unsigned long) line, reason);
    }
    sim_batch_fail("load error", "Stop at end of stage %s: %s", identity_get_load_stage(), reason);
}

/**
 * Opens the input records, and ends the process if an input has no channel, or more than one
 */
static sim_file_in_t *sim_batch_open_inputs(
    const sim_batch_t *batch)
{
    sim_file_in_t *files = NULL;
    const sim_in_t *in;
    uint32_t count;
    int i;

    for (i = 0; i < batch->in_count; i++) {
        files = sim_file_in_open(files, batch->in_paths[i]);
    }
    for (in = sim_in_get_next(NULL); in != NULL; in = sim_in_get_next(in)) {
        count = sim_file_in_count_sources(files, in);
        if (count == 0) {
            sim_batch_fail("config error", "Missing channel %s in " SIM_BATCH_ENV_IN, sim_in_get_name(in));
        }
        if (count > 1) {
            sim_batch_fail("config error", "Duplicate channel %s in " SIM_BATCH_ENV_IN, sim_in_get_name(in));
        }
    }
    return files;
}

static void sim_batch_task(
    void *storage)
{
    const sim_batch_t *batch = storage;
    sim_file_in_t *inputs;
    sim_file_out_t *outputs = NULL;
    sch_sim_t *next;
    uint64_t due_us;

    sim_wait_load();
    /* The main task still logs its last lines, which a short simulation would cut off */
    rtos_yield_all();
    sim_batch_check_load();
    if (!sim_exists()) {
        sim_batch_fail("config error", "Missing module sch_sim");
    }
    inputs = sim_batch_open_inputs(batch);
    if (sim_out_get_next(NULL) != NULL) {
        if (batch->out_dir == NULL) {
            sim_batch_fail("config error", "Missing environment variable %s", SIM_BATCH_ENV_OUT);
        }
        outputs = sim_file_out_open_all(batch->out_dir, inputs);
    }

    for (;;) {
        next = sch_sim_get_next();
        due_us = sch_sim_get_due_us(next);
        if (due_us >= batch->duration_us) {
            break;
        }
        model_time_set((model_time_t) {.us = due_us});
        sim_file_in_advance_all(inputs, due_us);
        sch_sim_run(next);
        sim_file_out_drain_all(outputs);
    }
    model_time_set((model_time_t) {.us = batch->duration_us});
    sim_file_out_close_all(outputs);
    sim_batch_exit(EXIT_SUCCESS);
}
