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
 * The module `fault_report`: the writer of the fault monitoring (core/fault_monitor.h), to a text file on a disk.
 *
 * The task of the fault monitoring runs it, so it has none of its own. The file is open only during a line, so that a
 * loss of power leaves the lines before it and the disk can be exported between two lines.
 */

#include "management/record/fault_report_md.h"

#include "core/config.h"
#include "core/disk_access.h"
#include "core/disk_numbered.h"
#include "core/fault_monitor.h"
#include "core/file.h"
#include "core/identity.h"
#include "core/log.h"
#include "core/module.h"
#include "integration/rtos.h"

#include "tinyprintf.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* The longest one is that of a stopped load, or a line of the fault monitoring behind its time */
#define FAULT_REPORT_LINE_SIZE 128

typedef enum fault_report_state_e {
    /* The next line creates a file */
    FAULT_REPORT_NO_FILE = 0,
    FAULT_REPORT_FILE
} fault_report_state_t;

/* After the load, of the task of the fault monitoring only */
typedef struct fault_report_s {
    file_t *file;
    disk_numbered_t files;
    fault_report_state_t state;
    /* Of the last line: the log has one line for a row of failures */
    file_status_t result;
} fault_report_t;

static bool fault_report_write(
    const char *line,
    void *storage);

MD_STORAGE(fault_report, fault_report_t);

int fault_report_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    fault_report_t *report = storage;
    const char *disk = args[FAULT_REPORT_ARG_DISK].name;
    const disk_access_t *dacc = disk_access_get(disk);

    if (dacc == NULL) {
        cf_error("Unknown disk %s", disk);
        return -1;
    }
    if (disk_access_is_read_only(dacc)) {
        cf_error("Read-only disk %s", disk);
        return -1;
    }
    report->file = file_alloc();
    if (report->file == NULL || disk_numbered_init(&report->files, disk, "fault", ".txt") < 0) {
        return -1;
    }
    if (!fault_monitor_set_writer(fault_report_write, report)) {
        cf_error("Dup fault_report");
        return -1;
    }
    return 0;
}

static file_status_t fault_report_write_line(
    fault_report_t *report,
    char *line)
{
    uint32_t len = (uint32_t) strlen(line);

    line[len++] = '\n';
    return file_write(report->file, line, len);
}

/**
 * Writes the lines about the start. Not inlined, as the function below: an open takes the most stack, and needs no line
 */
static __attribute__((noinline)) file_status_t fault_report_write_start(
    fault_report_t *report)
{
    /* One more than a line has, for its end */
    char line[FAULT_REPORT_LINE_SIZE + 1];
    file_status_t res = FILE_OK;
    uint8_t i;

    for (i = 0; res == FILE_OK && identity_format(i, line, FAULT_REPORT_LINE_SIZE); i++) {
        res = fault_report_write_line(report, line);
    }
    return res;
}

static __attribute__((noinline)) file_status_t fault_report_write_fault(
    fault_report_t *report,
    const char *text)
{
    char line[FAULT_REPORT_LINE_SIZE + 1];
    uint32_t ms = rtos_ticks_to_ms(rtos_tick_count());

    tfp_snprintf(
        line,
        FAULT_REPORT_LINE_SIZE,
        "%lu:%02lu:%02lu.%03lu %s",
        (unsigned long) (ms / 3600000),
        (unsigned long) (ms / 60000 % 60),
        (unsigned long) (ms / 1000 % 60),
        (unsigned long) (ms % 1000),
        text);
    return fault_report_write_line(report, line);
}

/**
 * Creates the file with the lines about the start
 */
static file_status_t fault_report_create(
    fault_report_t *report)
{
    file_status_t close_res;
    file_status_t res = disk_numbered_create(&report->files, report->file);

    if (res != FILE_OK) {
        return res;
    }
    res = fault_report_write_start(report);
    close_res = file_close(report->file);
    res = (res == FILE_OK) ? close_res : res;
    if (res != FILE_OK) {
        /* A full disk would collect a file at each try */
        file_remove(disk_numbered_get_path(&report->files));
    }
    return res;
}

static file_status_t fault_report_append(
    fault_report_t *report,
    const char *text)
{
    file_status_t close_res;
    file_status_t res = file_open(report->file, disk_numbered_get_path(&report->files), FILE_MODE_APPEND);

    if (res != FILE_OK) {
        return res;
    }
    res = fault_report_write_fault(report, text);
    close_res = file_close(report->file);
    return (res == FILE_OK) ? close_res : res;
}

/**
 * Appends the line, and creates the file before if there is none
 */
static file_status_t fault_report_store(
    fault_report_t *report,
    const char *line)
{
    file_status_t res;

    if (report->state == FAULT_REPORT_NO_FILE) {
        res = fault_report_create(report);
        if (res != FILE_OK) {
            return res;
        }
        report->state = FAULT_REPORT_FILE;
        log_println("fault report: %s", disk_numbered_get_path(&report->files));
    }
    res = fault_report_append(report, line);
    if (res == FILE_NOT_FOUND) {
        /* Removed, or another card */
        report->state = FAULT_REPORT_NO_FILE;
    }
    return res;
}

bool fault_report_write(
    const char *line,
    void *storage)
{
    fault_report_t *report = storage;
    file_status_t res;

    /* The digest and the result of the load are final after it, and a missing card does not delay it */
    if (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        return false;
    }
    res = fault_report_store(report, line);
    if (res == FILE_EXPORTED) {
        /* No failure: the line waits for the return of the disk */
        return false;
    }
    if (res != FILE_OK && res != report->result) {
        log_println("[report error]: Cannot write %s, error %d", disk_numbered_get_path(&report->files), (int) res);
    }
    report->result = res;
    return res == FILE_OK;
}
