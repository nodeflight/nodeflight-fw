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
 * Checks the module `fault_report` on a disk in RAM, as the writer of the fault monitoring: the content and the number
 * of the file, a missing and an exported disk, and the rejected lines. The tests are one start of the firmware, in
 * their order. The ticks jump over the long waits.
 *
 * @program-verifies nffwmgt-rec-4@1
 */

#include "core/disk_access.h"
#include "core/fault_monitor.h"
#include "core/identity.h"
#include "core/log.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"

#include "FreeRTOS.h"
#include "ff.h"
#include "greatest.h"
#include "task.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t fault_report_test_data[TEST_DISK_SECTORS * FF_MAX_SS];
static volatile bool fault_report_test_missing;
static bool fault_report_test_read_only;
static volatile uint32_t fault_report_test_writes;

static fault_monitor_t *fault_report_test_spi;

static char fault_report_test_text[2048];
static char fault_report_test_log[1024];

static DSTATUS fault_report_test_status(
    void *storage)
{
    return fault_report_test_missing ? STA_NOINIT | STA_NODISK : fault_report_test_read_only ? STA_PROTECT : 0;
}

static DRESULT fault_report_test_read(
    void *storage,
    BYTE *buff,
    LBA_t sector,
    UINT count)
{
    if (fault_report_test_missing || sector + count > TEST_DISK_SECTORS) {
        return RES_ERROR;
    }
    memcpy(buff, &fault_report_test_data[sector * FF_MAX_SS], count * FF_MAX_SS);
    return RES_OK;
}

static DRESULT fault_report_test_write(
    void *storage,
    const BYTE *buff,
    LBA_t sector,
    UINT count)
{
    if (fault_report_test_missing || sector + count > TEST_DISK_SECTORS) {
        return RES_ERROR;
    }
    memcpy(&fault_report_test_data[sector * FF_MAX_SS], buff, count * FF_MAX_SS);
    fault_report_test_writes++;
    return RES_OK;
}

static disk_access_t fault_report_test_disk = {
    .name = "ext",
    .initialize = fault_report_test_status,
    .status = fault_report_test_status,
    .read = fault_report_test_read,
    .write = fault_report_test_write,
    .ioctl = test_disk_ioctl,
};

static void fault_report_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    if (strncmp(message, "fault report:", 13) == 0 || strncmp(message, "[report error]", 14) == 0) {
        strncat(fault_report_test_log, message, sizeof(fault_report_test_log) - strlen(fault_report_test_log) - 2);
        strcat(fault_report_test_log, "\n");
    }
}

static int fault_report_test_load(
    const char *text)
{
    return test_disk_load(text, strlen(text));
}

/** Lets 10 s pass, the time between two lines of a fault or two tries, and then a line be written */
static void fault_report_test_next(
    void)
{
    xTaskCatchUpTicks(rtos_ms_to_ticks(10000));
    rtos_delay(rtos_ms_to_ticks(300));
}

/** Returns the content of a file of the disk, or "" without one */
static const char *fault_report_test_get(
    const char *path)
{
    FIL fil;
    UINT len = 0;

    if (f_open(&fil, path, FA_READ) == FR_OK) {
        f_read(&fil, fault_report_test_text, sizeof(fault_report_test_text) - 1, &len);
        f_close(&fil);
    }
    fault_report_test_text[len] = '\0';
    return fault_report_test_text;
}

/**
 * Returns the lines after those about the start, without their times and with ";" as their end; "?" for a line without a
 * valid time
 */
static const char *fault_report_test_lines(
    const char *path)
{
    static char lines[1024];
    unsigned int h, m, sec, ms;
    char *line = strstr(fault_report_test_get(path), "\nload: ");
    char *out = lines;
    int len;

    line = (line != NULL) ? strchr(line + 1, '\n') : NULL;
    for (line = (line != NULL) ? line + 1 : ""; *line != '\0'; line = strchr(line, '\n') + 1) {
        if (sscanf(line, "%u:%2u:%2u.%3u %n", &h, &m, &sec, &ms, &len) != 4 || strchr(line, '\n') == NULL) {
            return "?";
        }
        for (line += len; *line != '\n'; line++) {
            *out++ = *line;
        }
        *out++ = ';';
    }
    *out = '\0';
    return lines;
}

/* The start goes on without a card, with one line in the log */
TEST fault_report_test_missing_disk(
    void)
{
    fault_report_test_missing = true;
    ASSERT_EQ(0, fault_report_test_load("begin main 0.1\nmod - fault_report ext\nend main\n"));
    fault_monitor_report(fault_report_test_spi);
    fault_report_test_next();
    fault_report_test_next();
    ASSERT_STR_EQ("[report error]: Cannot write /ext/fault, FR 3\n", fault_report_test_log);

    fault_report_test_log[0] = '\0';
    fault_report_test_missing = false;
    fault_monitor_report(fault_report_test_spi);
    fault_report_test_next();
    PASS();
}

/* The number after the highest one, the lines about the start, and the faults from before the disk was there */
TEST fault_report_test_content(
    void)
{
    char line[LOG_MAX_LEN + 1];
    const char *text;
    uint8_t i;

    ASSERT_STR_EQ("fault report: /ext/fault/00042.txt\n", fault_report_test_log);
    text = fault_report_test_get("/ext/fault/00042.txt");
    for (i = 0; identity_format(i, line, sizeof(line)); i++) {
        ASSERT_EQ(0, strncmp(text, line, strlen(line)));
        text += strlen(line);
        ASSERT_EQ('\n', *text++);
    }
    ASSERT_EQ(4, i);
    ASSERT(strstr(fault_report_test_text, "\nload: complete\n") != NULL);
    ASSERT_STR_EQ("start;test.spi imu x2;", fault_report_test_lines("/ext/fault/00042.txt"));

    /* Nothing new, nothing written */
    fault_report_test_writes = 0;
    fault_report_test_next();
    ASSERT_EQ(0, fault_report_test_writes);
    fault_monitor_report(fault_report_test_spi);
    fault_report_test_next();
    ASSERT_STR_EQ("start;test.spi imu x2;test.spi imu x1;", fault_report_test_lines("/ext/fault/00042.txt"));
    PASS();
}

/* An exported disk is left alone, and then the same file goes on. A removed file has a new one with the next line */
TEST fault_report_test_export(
    void)
{
    disk_access_allow_export(&fault_report_test_disk);
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(&fault_report_test_disk));
    fault_report_test_log[0] = '\0';
    fault_report_test_writes = 0;
    fault_monitor_report(fault_report_test_spi);
    fault_report_test_next();
    ASSERT_EQ(0, fault_report_test_writes);
    ASSERT_STR_EQ("", fault_report_test_log);

    disk_access_reclaim(&fault_report_test_disk);
    fault_report_test_next();
    ASSERT_STR_EQ("", fault_report_test_log);
    ASSERT_STR_EQ(
        "start;test.spi imu x2;test.spi imu x1;test.spi imu x1;", fault_report_test_lines("/ext/fault/00042.txt"));

    ASSERT_EQ(FR_OK, f_unlink("/ext/fault/00042.txt"));
    fault_monitor_report(fault_report_test_spi);
    fault_report_test_next();
    fault_report_test_next();
    ASSERT_STR_EQ("test.spi imu x1;", fault_report_test_lines("/ext/fault/00042.txt"));
    PASS();
}

TEST fault_report_test_rejects(
    void)
{
    fault_report_test_read_only = true;
    ASSERT_EQ(-1, fault_report_test_load("begin a 0.1\nmod - fault_report ext\nend a\n"));
    ASSERT_STR_EQ("Read-only disk ext", identity_get_load_reason());
    ASSERT_EQ(-1, fault_report_test_load("begin a 0.1\nmod - fault_report other\nend a\n"));
    ASSERT_STR_EQ("Unknown disk other", identity_get_load_reason());
    fault_report_test_read_only = false;
    ASSERT_EQ(-1, fault_report_test_load("begin a 0.1\nmod - fault_report ext\nend a\n"));
    ASSERT_STR_EQ("Dup fault_report", identity_get_load_reason());
    PASS();
}

SUITE(fault_report_suite)
{
    RUN_TEST(fault_report_test_missing_disk);
    RUN_TEST(fault_report_test_content);
    RUN_TEST(fault_report_test_export);
    RUN_TEST(fault_report_test_rejects);
}

GREATEST_MAIN_DEFS();

/** Makes the disk, with a report of an earlier start */
static bool fault_report_test_set_up(
    void)
{
    static BYTE work[FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_FAT};
    FIL fil;

    return test_disk_start() && disk_access_register(&fault_report_test_disk) == 0 &&
           f_mkfs("/ext", &parm, work, sizeof(work)) == FR_OK && f_mkdir("/ext/fault") == FR_OK &&
           f_open(&fil, "/ext/fault/00041.txt", FA_WRITE | FA_CREATE_NEW) == FR_OK && f_close(&fil) == FR_OK;
}

static void fault_report_test_task(
    void *storage)
{
    static log_output_t output;

    if (!fault_report_test_set_up()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    log_register(&output, fault_report_test_log_handler, NULL);
    fault_monitor_init();
    fault_report_test_spi = fault_monitor_register("test.spi", "imu");
    if (fault_report_test_spi == NULL) {
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(fault_report_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, fault_report_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
