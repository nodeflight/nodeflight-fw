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
 * Checks the module `recorder` on loaded configurations and a disk in RAM: the files against the values of the
 * schedule, through the decoder of lib/nfrec.h, their numbers, a slow, full and failing disk, the hold of the disk,
 * the protection of the open file, and the rejected lines.
 *
 * The tests run in a task below the recorders, as the loader on a device: a trigger returns after the run of the
 * schedule, and after the recorder has written what it can. A test that delays the disk waits for it.
 *
 * With RECORDER_TEST_OUT, the path of a file on the host, the program writes a record there, for tools/nfrec.py.
 */

#include "core/capture.h"
#include "core/config.h"
#include "core/disk_access.h"
#include "core/fault_monitor.h"
#include "core/file.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/log.h"
#include "lib/nfrec.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_fault.h"
#include "integration/rtos.h"

#include "ff.h"
#include "greatest.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RECORDER_TEST_NAME_64 "@abcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabc"

/* The schedule is its own source with a decimation that the test never reaches: only the test triggers it */
static const char recorder_test_cfg[] =
    "begin main 0.1\n"
    "sch fast 1\n"
    "mod - sch_manual fast 8000\n"
    "var x float 0\n"
    "var b bool false\n"
    "var n int 0\n"
    "var run bool false\n"
    "var run_wide bool false\n"
    "var run_empty bool true\n"
    "var abcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabc float 2.5\n"
    "mod sum add_f fast @x @x\n"
    "mod rec recorder fast int 4 4096 1 @run\n"
    "mod - rec_f rec sum.out\n"
    "mod - rec_b rec @b\n"
    "mod - rec_i rec @n\n"
    "mod wide recorder fast int 255 32896 3 @run_wide\n"
    "mod - rec_i wide @n\n"
    "mod - rec_f wide " RECORDER_TEST_NAME_64 "\n"
    "mod empty recorder fast int 1 384 1 @run_empty\n"
    "end main\n";

/* Samples of rec: 20 bytes, in 4096 bytes, and one place stays free */
#define RECORDER_TEST_RING (4096 / 20 - 1)

#define RECORDER_TEST_SAMPLES_MAX 20000

typedef struct {
    nfrec_head_t head;
    nfrec_channel_t channels[4];
    uint32_t count;
    struct {
        uint32_t number;
        uint32_t values[4];
    } samples[RECORDER_TEST_SAMPLES_MAX];
    /* Bytes behind the last whole sample */
    uint32_t rest;
} recorder_test_record_t;

static recorder_test_record_t recorder_test_rec;
static uint8_t recorder_test_data[TEST_DISK_SECTORS * FF_MAX_SS];

static sc_t *recorder_test_sched;
static disk_access_t *recorder_test_disk;
static file_t *recorder_test_other;

static float *recorder_test_x;
static bool *recorder_test_b;
static int32_t *recorder_test_n;
static bool *recorder_test_run;
static bool *recorder_test_run_wide;

/* What the next writes of the disk do */
static enum {
    RECORDER_TEST_WRITE_OK,
    /* Waits until the test sets another mode */
    RECORDER_TEST_WRITE_BLOCK,
    RECORDER_TEST_WRITE_FAIL
} volatile recorder_test_write_mode;

/* The card is not in its slot: each access fails */
static volatile bool recorder_test_removed;

static volatile uint32_t recorder_test_syncs;

/* The lines of the recorder in the log since the last clear */
static char recorder_test_log[1024];
static volatile int recorder_test_log_lines;

/* Of the last line of `rec` about the disk: the fill of the ring in percent, and the longest write */
static volatile int recorder_test_log_fill;
static volatile int recorder_test_log_write_ms;

/* The log has a line of the fault of `rec` */
static volatile bool recorder_test_log_lost;

static void recorder_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    int fill;
    int write_ms;

    if (sscanf(message, "recorder rec: buffer %d %%, write %d ms", &fill, &write_ms) == 2) {
        recorder_test_log_fill = fill;
        recorder_test_log_write_ms = write_ms;
    }
    if (strncmp(message, "recorded ", 9) == 0 || strncmp(message, "[recorder error]", 16) == 0) {
        strcat(recorder_test_log, message);
        strcat(recorder_test_log, "\n");
        recorder_test_log_lines++;
    }
    if (strncmp(message, "[fault]: recorder.lost rec x", 28) == 0) {
        recorder_test_log_lost = true;
    }
}

static int recorder_test_initialize(
    void *storage)
{
    return recorder_test_removed ? -1 : test_disk_initialize(storage);
}

static bool recorder_test_is_ready(
    void *storage)
{
    return !recorder_test_removed && test_disk_is_ready(storage);
}

static int recorder_test_read_sectors(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    return recorder_test_removed ? -1 : test_disk_read(storage, dst, sector, count);
}

static int recorder_test_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    while (recorder_test_write_mode == RECORDER_TEST_WRITE_BLOCK) {
        rtos_delay(1);
    }
    if (recorder_test_removed || recorder_test_write_mode == RECORDER_TEST_WRITE_FAIL) {
        return -1;
    }
    return test_disk_write(storage, src, sector, count);
}

static int recorder_test_disk_sync(
    void *storage)
{
    recorder_test_syncs++;
    return recorder_test_removed ? -1 : 0;
}

/**
 * Waits for the next lines of the recorders in the log, at most 2 s
 */
static enum greatest_test_res recorder_test_expect_log(
    const char *lines,
    int count)
{
    int i;

    for (i = 0; i < 2000 && recorder_test_log_lines < count; i++) {
        rtos_delay(1);
    }
    /* A line too many follows at once */
    rtos_delay(3);
    ASSERT_STR_EQ(lines, recorder_test_log);
    recorder_test_log[0] = '\0';
    recorder_test_log_lines = 0;
    PASS();
}

/**
 * Runs the schedule count times: run i has the values x = i / 4, b = i odd, n = i, from n on
 */
static void recorder_test_trigger(
    int count)
{
    while (count-- > 0) {
        *recorder_test_n += 1;
        *recorder_test_b = (*recorder_test_n & 1) != 0;
        *recorder_test_x = (float) *recorder_test_n / 4;
        sc_trigger(recorder_test_sched);
    }
}

static uint32_t recorder_test_size(
    const char *path)
{
    FILINFO fno;

    return (f_stat(path, &fno) == FR_OK) ? (uint32_t) fno.fsize : 0;
}

/**
 * Reads a file with the decoder of the format into recorder_test_rec
 */
static enum greatest_test_res recorder_test_read(
    const char *path)
{
    recorder_test_record_t *rec = &recorder_test_rec;
    uint32_t sample[2 + UINT8_MAX];
    lk_type_t types[4];
    uint32_t samples_at;
    uint32_t used;
    uint32_t pos;
    UINT len;
    FIL fil;
    uint8_t i;

    ASSERT_EQ_FMT(FR_OK, f_open(&fil, path, FA_READ), "%d");
    ASSERT_EQ(FR_OK, f_read(&fil, recorder_test_data, sizeof(recorder_test_data), &len));
    f_close(&fil);

    ASSERT_EQ_FMT(NFREC_OK, nfrec_decode_head(recorder_test_data, len, &rec->head, &pos, &samples_at), "%d");
    ASSERT(rec->head.channel_count <= 4);
    for (i = 0; i < rec->head.channel_count; i++) {
        ASSERT_EQ(NFREC_OK, nfrec_decode_channel(&recorder_test_data[pos], len - pos, &rec->channels[i], &used));
        types[i] = rec->channels[i].type;
        pos += used;
    }
    ASSERT_EQ_FMT(samples_at, pos, "%u");
    rec->count = 0;
    for (; len - pos >= nfrec_sample_size(rec->head.channel_count); pos += nfrec_sample_size(rec->head.channel_count)) {
        ASSERT(rec->count < RECORDER_TEST_SAMPLES_MAX);
        ASSERT_EQ(
            NFREC_OK,
            nfrec_decode_sample(&recorder_test_data[pos], types, rec->head.channel_count, (capture_sample_t *) sample));
        rec->samples[rec->count].number = sample[0];
        memcpy(rec->samples[rec->count].values, &sample[2], rec->head.channel_count * sizeof(uint32_t));
        ASSERT(rec->count > 0 || sample[1] == 0);
        rec->count++;
    }
    rec->rest = len - pos;
    PASS();
}

/**
 * Checks sample index of a file of `rec`: its number, and the values of the run with the given n
 */
static enum greatest_test_res recorder_test_sample(
    uint32_t index,
    uint32_t number,
    int32_t n)
{
    float out;

    ASSERT(index < recorder_test_rec.count);
    ASSERT_EQ_FMT(number, recorder_test_rec.samples[index].number, "%u");
    memcpy(&out, &recorder_test_rec.samples[index].values[0], sizeof(out));
    ASSERT_EQ((float) n / 2, out);
    ASSERT_EQ_FMT((uint32_t) (n & 1), recorder_test_rec.samples[index].values[1], "%u");
    ASSERT_EQ_FMT(n, (int32_t) recorder_test_rec.samples[index].values[2], "%d");
    PASS();
}

/**
 * Checks that a file of `rec` holds count samples without a gap, the first one of the run with the given n
 */
static enum greatest_test_res recorder_test_samples(
    const char *path,
    uint32_t count,
    int32_t n)
{
    uint32_t i;

    CHECK_CALL(recorder_test_read(path));
    ASSERT_EQ_FMT(count, recorder_test_rec.count, "%u");
    ASSERT_EQ(0, recorder_test_rec.rest);
    for (i = 0; i < count; i++) {
        CHECK_CALL(recorder_test_sample(i, i, n + (int32_t) i));
    }
    PASS();
}

/**
 * Removes every file of the directory of records, and the directory
 */
static void recorder_test_remove_all(
    void)
{
    char path[64];
    FILINFO fno;
    DIR dir;

    while (f_opendir(&dir, "/int/rec") == FR_OK && f_readdir(&dir, &fno) == FR_OK && fno.fname[0] != '\0') {
        snprintf(path, sizeof(path), "/int/rec/%.40s", fno.fname);
        if (f_unlink(path) != FR_OK) {
            return;
        }
    }
    f_unlink("/int/rec");
}

static void recorder_test_setup(
    void *storage)
{
    recorder_test_remove_all();
    recorder_test_log[0] = '\0';
    recorder_test_log_lines = 0;
}

/* Ends the recordings of a failed test too */
static void recorder_test_teardown(
    void *storage)
{
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    recorder_test_removed = false;
    *recorder_test_run = false;
    *recorder_test_run_wide = false;
    recorder_test_trigger(1);
    rtos_delay(5);
    recorder_test_trigger(1);
}

/* The header, and every value of a file longer than several chunks, from the run that sees true to that before false */
TEST recorder_test_file(
    void)
{
    const char *names[3] = {"sum.out", "@b", "@n"};
    const lk_type_t types[3] = {LK_TYPE_FLOAT, LK_TYPE_BOOL, LK_TYPE_INT};
    const nfrec_head_t *head = &recorder_test_rec.head;
    uint8_t digest[SHA256_SIZE];
    const uint8_t *build_id = NULL;
    int32_t first;
    int i;

    *recorder_test_n = -500;
    recorder_test_trigger(3);
    ASSERT_EQ(FR_NO_PATH, f_stat("/int/rec/00001.nfrec", &(FILINFO) {0}));

    *recorder_test_run = true;
    first = *recorder_test_n + 1;
    /* The digest of the header is that of the start, with n of the first run */
    *recorder_test_n = first;
    *recorder_test_b = (first & 1) != 0;
    *recorder_test_x = (float) first / 4;
    param_get_digest(digest);
    *recorder_test_n -= 1;
    recorder_test_trigger(3000);
    *recorder_test_run = false;
    recorder_test_trigger(5);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 3000 samples, 0 dropped\n", 1));

    CHECK_CALL(recorder_test_samples("/int/rec/00001.nfrec", 3000, first));
    ASSERT_EQ(identity_get_build_id(&build_id), head->build_id_len);
    ASSERT_MEM_EQ(build_id, head->build_id, head->build_id_len);
    ASSERT_MEM_EQ(identity_get_config_digest(), head->config_digest, SHA256_SIZE);
    ASSERT_MEM_EQ(digest, head->param_digest, SHA256_SIZE);
    ASSERT_STR_EQ("fast", head->schedule);
    ASSERT_EQ(sc_get_period(recorder_test_sched), head->period_sec);
    ASSERT_EQ(1, head->decimation);
    ASSERT_EQ(3, head->channel_count);
    for (i = 0; i < 3; i++) {
        ASSERT_EQ(types[i], recorder_test_rec.channels[i].type);
        ASSERT_STR_EQ(names[i], recorder_test_rec.channels[i].name);
    }
    PASS();
}

/**
 * Each edge gives a file with the next number, a run of true a file of one sample
 *
 * @verifies nffwmgt-rec-1@1
 * @verifies nffwmgt-rec-2@1
 */
TEST recorder_test_two(
    void)
{
    int32_t first = *recorder_test_n + 1;

    *recorder_test_run = true;
    recorder_test_trigger(1);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    *recorder_test_run = true;
    recorder_test_trigger(200);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log(
        "recorded /int/rec/00001.nfrec: 1 samples, 0 dropped\n"
        "recorded /int/rec/00002.nfrec: 200 samples, 0 dropped\n",
        2));
    CHECK_CALL(recorder_test_samples("/int/rec/00001.nfrec", 1, first));
    CHECK_CALL(recorder_test_samples("/int/rec/00002.nfrec", 200, first + 2));
    PASS();
}

/* Decimation, a name of 64 bytes, and more memory than the channels in use need */
TEST recorder_test_decimation(
    void)
{
    int32_t first = *recorder_test_n + 1;
    uint32_t i;

    *recorder_test_run_wide = true;
    recorder_test_trigger(1000);
    *recorder_test_run_wide = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 334 samples, 0 dropped\n", 1));
    CHECK_CALL(recorder_test_read("/int/rec/00001.nfrec"));
    ASSERT_EQ(3, recorder_test_rec.head.decimation);
    ASSERT_EQ(2, recorder_test_rec.head.channel_count);
    ASSERT_STR_EQ(RECORDER_TEST_NAME_64, recorder_test_rec.channels[1].name);
    ASSERT_EQ(334, recorder_test_rec.count);
    for (i = 0; i < 334; i++) {
        ASSERT_EQ(i, recorder_test_rec.samples[i].number);
        ASSERT_EQ(first + 3 * (int32_t) i, (int32_t) recorder_test_rec.samples[i].values[0]);
        ASSERT_EQ(0x40200000, recorder_test_rec.samples[i].values[1]);
    }
    PASS();
}

/* Two recorders that start in the same run get two numbers */
TEST recorder_test_both(
    void)
{
    *recorder_test_run = true;
    *recorder_test_run_wide = true;
    recorder_test_write_mode = RECORDER_TEST_WRITE_BLOCK;
    recorder_test_trigger(9);
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    rtos_delay(20);
    recorder_test_trigger(9);
    *recorder_test_run = false;
    *recorder_test_run_wide = false;
    recorder_test_trigger(1);
    rtos_delay(20);
    ASSERT_EQ(2, recorder_test_log_lines);
    ASSERT(strstr(recorder_test_log, "00001.nfrec") != NULL);
    ASSERT(strstr(recorder_test_log, "00002.nfrec") != NULL);
    ASSERT(strstr(recorder_test_log, ": 18 samples, 0 dropped") != NULL);
    ASSERT(strstr(recorder_test_log, ": 6 samples, 0 dropped") != NULL);
    PASS();
}

/**
 * Records one sample
 */
static void recorder_test_one(
    void)
{
    *recorder_test_run = true;
    recorder_test_trigger(1);
    *recorder_test_run = false;
    recorder_test_trigger(1);
}

/**
 * The number after the highest: gaps stay, other names do not count, and the last number ends it
 *
 * @verifies nffwmgt-rec-2@1
 */
TEST recorder_test_numbers(
    void)
{
    ASSERT_EQ(FR_OK, f_mkdir("/int/rec"));
    ASSERT_EQ(0, test_disk_file("/int/rec/00003.nfrec", "a", 1));
    ASSERT_EQ(0, test_disk_file("/int/rec/00017.NFREC", "a", 1));
    ASSERT_EQ(0, test_disk_file("/int/rec/00005.nfrec", "a", 1));
    ASSERT_EQ(0, test_disk_file("/int/rec/00020.nfre", "a", 1));
    ASSERT_EQ(0, test_disk_file("/int/rec/00021.nfrec2", "a", 1));
    ASSERT_EQ(0, test_disk_file("/int/rec/000022.nfrec", "a", 1));
    ASSERT_EQ(0, test_disk_file("/int/rec/23.nfrec", "a", 1));
    recorder_test_one();
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00018.nfrec: 1 samples, 0 dropped\n", 1));

    ASSERT_EQ(0, test_disk_file("/int/rec/99998.nfrec", "a", 1));
    recorder_test_one();
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/99999.nfrec: 1 samples, 0 dropped\n", 1));
    recorder_test_one();
    CHECK_CALL(recorder_test_expect_log("[recorder error]: No number left /int/rec\n", 1));
    ASSERT_EQ(1, recorder_test_size("/int/rec/99998.nfrec"));
    PASS();
}

/**
 * The ring takes the samples while the disk blocks, also the opening of the file; those beyond its size are a gap
 *
 * @verifies nffwmgt-val-2@1
 */
TEST recorder_test_overflow(
    void)
{
    int32_t first = *recorder_test_n + 1;
    uint32_t i;

    *recorder_test_run = true;
    recorder_test_write_mode = RECORDER_TEST_WRITE_BLOCK;
    recorder_test_trigger(RECORDER_TEST_RING);
    ASSERT_EQ_FMT(0u, fault_monitor_test_count("recorder.lost", "rec"), "%u");
    recorder_test_trigger(50);
    /* While the disk is still busy: a loss of power leaves no other trace in the log */
    ASSERT_EQ_FMT(50u, fault_monitor_test_count("recorder.lost", "rec"), "%u");
    ASSERT_EQ_FMT(0u, fault_monitor_test_count("recorder.lost", "wide"), "%u");
    for (i = 0; i < 2000 && !recorder_test_log_lost; i++) {
        rtos_delay(1);
    }
    ASSERT(recorder_test_log_lost);
    ASSERT_EQ(0, recorder_test_log_lines);
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    rtos_delay(20);
    recorder_test_trigger(10);
    ASSERT_EQ_FMT(50u, fault_monitor_test_count("recorder.lost", "rec"), "%u");
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 213 samples, 50 dropped\n", 1));
    ASSERT_EQ(203, RECORDER_TEST_RING);
    /* The disk was busy at least while the test waited for the line of the fault */
    ASSERT_EQ(100, recorder_test_log_fill);
    ASSERT_GTE(recorder_test_log_write_ms, i);

    CHECK_CALL(recorder_test_read("/int/rec/00001.nfrec"));
    ASSERT_EQ_FMT(213u, recorder_test_rec.count, "%u");
    for (i = 0; i < 213; i++) {
        uint32_t number = (i < RECORDER_TEST_RING) ? i : i + 50;

        CHECK_CALL(recorder_test_sample(i, number, first + (int32_t) number));
    }
    PASS();
}

/* The task moves the samples to its chunk long before the ring is half full, which leaves the ring for a busy disk */
TEST recorder_test_drain(
    void)
{
    int i;

    *recorder_test_run = true;
    for (i = 0; i < 400; i++) {
        recorder_test_trigger(5);
        rtos_delay(1);
    }
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 2000 samples, 0 dropped\n", 1));
    /* An eighth of the 204 places, and the samples of one step */
    ASSERT_IN_RANGE(6, recorder_test_log_fill, 6 + 8);
    PASS();
}

/* false and true again while the file is written: the next recording starts after it, and the samples until then count as
 * lost */
TEST recorder_test_restart(
    void)
{
    uint32_t lost = fault_monitor_test_count("recorder.lost", "rec");
    int32_t second;

    *recorder_test_run = true;
    recorder_test_write_mode = RECORDER_TEST_WRITE_BLOCK;
    recorder_test_trigger(5);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    ASSERT_EQ_FMT(lost, fault_monitor_test_count("recorder.lost", "rec"), "%u");
    /* A true that ends before the file is closed is lost as a whole */
    *recorder_test_run = true;
    recorder_test_trigger(2);
    *recorder_test_run = false;
    recorder_test_trigger(4);
    *recorder_test_run = true;
    recorder_test_trigger(3);
    ASSERT_EQ_FMT(lost + 5, fault_monitor_test_count("recorder.lost", "rec"), "%u");
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 5 samples, 0 dropped\n", 1));
    second = *recorder_test_n + 1;
    recorder_test_trigger(4);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00002.nfrec: 4 samples, 0 dropped\n", 1));
    CHECK_CALL(recorder_test_samples("/int/rec/00002.nfrec", 4, second));
    ASSERT_EQ_FMT(lost + 5, fault_monitor_test_count("recorder.lost", "rec"), "%u");
    PASS();
}

/* With a decimation, only the runs that would give a sample count as lost, from the first run on */
TEST recorder_test_restart_decimation(
    void)
{
    uint32_t lost = fault_monitor_test_count("recorder.lost", "wide");

    *recorder_test_run_wide = true;
    recorder_test_write_mode = RECORDER_TEST_WRITE_BLOCK;
    recorder_test_trigger(5);
    *recorder_test_run_wide = false;
    recorder_test_trigger(1);
    *recorder_test_run_wide = true;
    recorder_test_trigger(1);
    ASSERT_EQ_FMT(lost + 1, fault_monitor_test_count("recorder.lost", "wide"), "%u");
    recorder_test_trigger(2);
    ASSERT_EQ_FMT(lost + 1, fault_monitor_test_count("recorder.lost", "wide"), "%u");
    recorder_test_trigger(4);
    ASSERT_EQ_FMT(lost + 3, fault_monitor_test_count("recorder.lost", "wide"), "%u");
    /* A new start of `run` begins a new count */
    *recorder_test_run_wide = false;
    recorder_test_trigger(1);
    *recorder_test_run_wide = true;
    recorder_test_trigger(1);
    ASSERT_EQ_FMT(lost + 4, fault_monitor_test_count("recorder.lost", "wide"), "%u");
    *recorder_test_run_wide = false;
    recorder_test_trigger(1);
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 2 samples, 0 dropped\n", 1));
    PASS();
}

/* The samples reach the disk within the interval of the sync, without a full chunk, and a sync adds up nothing twice */
TEST recorder_test_sync(
    void)
{
    int32_t first = *recorder_test_n + 1;
    uint32_t syncs;

    *recorder_test_run = true;
    recorder_test_trigger(7);
    rtos_delay(50);
    syncs = recorder_test_syncs;
    ASSERT_EQ(0, recorder_test_size("/int/rec/00001.nfrec"));
    rtos_delay(1100);
    ASSERT_GT(recorder_test_syncs, syncs);
    /* As after a reset now */
    CHECK_CALL(recorder_test_samples("/int/rec/00001.nfrec", 7, first));
    /* The rest of the chunk that the sync wrote a part of, and more */
    recorder_test_trigger(2000);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 2007 samples, 0 dropped\n", 1));
    CHECK_CALL(recorder_test_samples("/int/rec/00001.nfrec", 2007, first));
    PASS();
}

/**
 * Checks that the disk is not held: an export succeeds, and the disk returns
 */
static enum greatest_test_res recorder_test_not_held(
    void)
{
    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(recorder_test_disk));
    disk_access_reclaim(recorder_test_disk);
    PASS();
}

/* An error ends the recording with one line, and the next edge starts a new one */
TEST recorder_test_write_error(
    void)
{
    file_t *file = recorder_test_other;

    *recorder_test_run = true;
    recorder_test_trigger(10);
    recorder_test_write_mode = RECORDER_TEST_WRITE_FAIL;
    /* More than a chunk */
    recorder_test_trigger(1000);
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Cannot write /int/rec/00001.nfrec, error 12\n", 1));
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    recorder_test_trigger(500);
    CHECK_CALL(recorder_test_expect_log("", 0));
    CHECK_CALL(recorder_test_not_held());
    /* The empty file is gone, and a new one in its directory entry is not taken for it */
    ASSERT_EQ(FILE_OK, file_open(file, "/int/rec/00001.nfrec", FILE_MODE_REPLACE));
    ASSERT_EQ(FILE_OK, file_close(file));
    ASSERT_EQ(FILE_OK, file_remove("/int/rec/00001.nfrec"));

    *recorder_test_run = false;
    recorder_test_trigger(1);
    recorder_test_one();
    rtos_delay(5);
    ASSERT_EQ(1, recorder_test_log_lines);
    ASSERT(strstr(recorder_test_log, ": 1 samples, 0 dropped") != NULL);
    PASS();
}

/* The card is removed during a recording and comes back: it has the samples until the last sync, and records again */
TEST recorder_test_card_removed(
    void)
{
    int32_t first = *recorder_test_n + 1;
    int32_t second;

    *recorder_test_run = true;
    recorder_test_trigger(7);
    /* Longer than the interval of the sync */
    rtos_delay(1150);
    recorder_test_removed = true;
    recorder_test_trigger(1000);
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Cannot write /int/rec/00001.nfrec, error 11\n", 1));
    CHECK_CALL(recorder_test_not_held());

    /* A start without the card */
    *recorder_test_run = false;
    recorder_test_trigger(1);
    *recorder_test_run = true;
    recorder_test_trigger(10);
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Cannot write /int/rec, error 10\n", 1));
    CHECK_CALL(recorder_test_not_held());

    /* The return of the card is no edge */
    recorder_test_removed = false;
    recorder_test_trigger(100);
    CHECK_CALL(recorder_test_expect_log("", 0));
    *recorder_test_run = false;
    recorder_test_trigger(1);
    second = *recorder_test_n + 1;
    *recorder_test_run = true;
    recorder_test_trigger(2000);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00002.nfrec: 2000 samples, 0 dropped\n", 1));
    CHECK_CALL(recorder_test_samples("/int/rec/00002.nfrec", 2000, second));
    CHECK_CALL(recorder_test_samples("/int/rec/00001.nfrec", 7, first));
    PASS();
}

/* A full disk ends the recording; the file holds what fits, and a start without room leaves no file */
TEST recorder_test_full(
    void)
{
    static const uint8_t fill[4096];
    int32_t first = *recorder_test_n + 1;
    UINT written = sizeof(fill);
    uint32_t i;
    FIL fil;

    ASSERT_EQ(FR_OK, f_mkdir("/int/rec"));
    ASSERT_EQ(FR_OK, f_open(&fil, "/int/fill", FA_WRITE | FA_CREATE_ALWAYS));
    while (written == sizeof(fill)) {
        ASSERT_EQ(FR_OK, f_write(&fil, fill, sizeof(fill), &written));
    }
    /* Room for about 20000 bytes, 1000 samples */
    ASSERT_EQ(FR_OK, f_lseek(&fil, f_size(&fil) - 20000));
    ASSERT_EQ(FR_OK, f_truncate(&fil));
    ASSERT_EQ(FR_OK, f_close(&fil));

    *recorder_test_run = true;
    recorder_test_trigger(3000);
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Disk full /int/rec/00001.nfrec\n", 1));
    CHECK_CALL(recorder_test_not_held());
    CHECK_CALL(recorder_test_read("/int/rec/00001.nfrec"));
    ASSERT_GT(recorder_test_rec.count, 900);
    for (i = 0; i < recorder_test_rec.count; i++) {
        CHECK_CALL(recorder_test_sample(i, i, first + (int32_t) i));
    }

    *recorder_test_run = false;
    recorder_test_trigger(1);
    recorder_test_one();
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Disk full /int/rec/00002.nfrec\n", 1));
    ASSERT_EQ(FR_NO_FILE, f_stat("/int/rec/00002.nfrec", &(FILINFO) {0}));
    ASSERT_EQ(FR_OK, f_unlink("/int/fill"));
    PASS();
}

/* A recording blocks the export of the disk, from the first run on; an exported disk fails a start */
TEST recorder_test_export(
    void)
{
    CHECK_CALL(recorder_test_not_held());
    *recorder_test_run = true;
    recorder_test_trigger(1);
    ASSERT_EQ(DISK_ACCESS_EXPORT_BUSY, disk_access_export(recorder_test_disk));
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 1 samples, 0 dropped\n", 1));

    ASSERT_EQ(DISK_ACCESS_EXPORT_OK, disk_access_export(recorder_test_disk));
    *recorder_test_run = true;
    recorder_test_trigger(100);
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Disk exported int\n", 1));
    /* The return of the disk is no edge */
    disk_access_reclaim(recorder_test_disk);
    recorder_test_trigger(100);
    CHECK_CALL(recorder_test_expect_log("", 0));
    *recorder_test_run = false;
    recorder_test_trigger(1);
    recorder_test_one();
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00002.nfrec: 1 samples, 0 dropped\n", 1));
    PASS();
}

/**
 * The file of a recording cannot be removed, renamed or overwritten until its end
 *
 * @verifies nffwmgt-file-3@1
 */
TEST recorder_test_protected(
    void)
{
    static const char path[] = "/int/rec/00001.nfrec";
    int32_t first = *recorder_test_n + 1;
    file_t *file = recorder_test_other;

    *recorder_test_run = true;
    recorder_test_trigger(300);
    ASSERT_EQ(FILE_BUSY, file_remove(path));
    ASSERT_EQ(FILE_BUSY, file_remove("/int/REC/00001.NFREC"));
    ASSERT_EQ(FILE_BUSY, file_rename(path, "/int/rec/a.nfrec", false));
    ASSERT_EQ(FILE_BUSY, file_rename("/int/boot.nfnet", path, true));
    ASSERT_EQ(FILE_BUSY, file_open(file, path, FILE_MODE_REPLACE));
    recorder_test_trigger(300);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 600 samples, 0 dropped\n", 1));
    CHECK_CALL(recorder_test_samples(path, 600, first));
    ASSERT_EQ(FILE_OK, file_remove(path));
    PASS();
}

static enum greatest_test_res recorder_test_load(
    const char *content)
{
    int res = test_disk_load(content, strlen(content));

    /* The parameters of the first load stay in place, but the new load has a set of its own */
    ASSERT_EQm(res == 0 ? content : identity_get_load_reason(), 0, res);
    PASS();
}

/**
 * `-` records from the end of the load on, in one file; a client of a running schedule waits for that end
 *
 * @verifies nffwmgt-rec-1@1
 */
TEST recorder_test_always(
    void)
{
    sc_t *sched;
    int i;

    CHECK_CALL(recorder_test_load(
        "begin always 0.1\n"
        "sch always 1\n"
        "mod - sch_manual always 100\n"
        "var n int 7\n"
        "mod always recorder always int 1 384 1 -\n"
        "mod - rec_i always @n\n"
        "end always\n"));
    sched = sc_get("always");

    /* Loading again: no recording */
    identity_init();
    for (i = 0; i < 5; i++) {
        sc_trigger(sched);
    }
    rtos_delay(5);
    ASSERT_EQ(FR_NO_FILE, f_stat("/int/rec/00001.nfrec", &(FILINFO) {0}));

    identity_load_complete();
    for (i = 0; i < 500; i++) {
        sc_trigger(sched);
    }
    rtos_delay(1100);
    CHECK_CALL(recorder_test_read("/int/rec/00001.nfrec"));
    ASSERT_EQ(500, recorder_test_rec.count);
    ASSERT_EQ(0, recorder_test_rec.samples[0].number);
    ASSERT_MEM_EQ(identity_get_config_digest(), recorder_test_rec.head.config_digest, SHA256_SIZE);

    /* An error ends it for good */
    recorder_test_write_mode = RECORDER_TEST_WRITE_FAIL;
    for (i = 0; i < 500; i++) {
        sc_trigger(sched);
    }
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Cannot write /int/rec/00001.nfrec, error 12\n", 1));
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    for (i = 0; i < 500; i++) {
        sc_trigger(sched);
    }
    CHECK_CALL(recorder_test_expect_log("", 0));
    CHECK_CALL(recorder_test_not_held());
    PASS();
}

/* The load creates the directory, and keeps one that exists */
TEST recorder_test_load_dir(
    void)
{
    FILINFO fno;

    ASSERT_EQ(FR_NO_FILE, f_stat("/int/rec", &fno));
    CHECK_CALL(recorder_test_load(
        "begin dir 0.1\n"
        "sch dir 1\n"
        "mod - sch_manual dir 100\n"
        "var off bool false\n"
        "mod dir recorder dir int 1 384 1 @off\n"
        "mod again recorder dir int 1 384 1 @off\n"
        "end dir\n"));
    ASSERT_EQ(FR_OK, f_stat("/int/rec", &fno));
    ASSERT((fno.fattrib & AM_DIR) != 0);
    CHECK_CALL(recorder_test_not_held());
    PASS();
}

/* A disk that fails during the load does not stop it, and the start of a recording creates the directory */
TEST recorder_test_load_dir_error(
    void)
{
    static const char cfg[] = "begin late 0.1\n"
                              "sch late 1\n"
                              "mod - sch_manual late 100\n"
                              "var n int 7\n"
                              "var late bool false\n"
                              "mod late recorder late int 1 384 1 @late\n"
                              "mod - rec_i late @n\n"
                              "end late\n";
    FILINFO fno;
    sc_t *sched;
    bool *run;
    int res;

    ASSERT_EQ(0, test_disk_file("/int/boot.nfnet", cfg, sizeof(cfg) - 1));
    lk_init();
    param_init();
    identity_init();
    recorder_test_write_mode = RECORDER_TEST_WRITE_FAIL;
    res = cf_init("/int/boot.nfnet");
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    ASSERT_EQ(0, res);
    ASSERT_EQ(FR_NO_FILE, f_stat("/int/rec", &fno));
    CHECK_CALL(recorder_test_expect_log("", 0));
    CHECK_CALL(recorder_test_not_held());

    sched = sc_get("late");
    run = param_get_value_ptr(param_get("late"));
    *run = true;
    sc_trigger(sched);
    *run = false;
    sc_trigger(sched);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 1 samples, 0 dropped\n", 1));
    PASS();
}

/* After a stop of the load, the recorder of the started stage records, and that of the failed one does not */
TEST recorder_test_degraded(
    void)
{
    const char cfg[] = "begin good 0.1\n"
                       "sch good 1\n"
                       "mod - sch_manual good 100\n"
                       "var n int 7\n"
                       "mod good recorder good int 1 384 1 -\n"
                       "mod - rec_i good @n\n"
                       "end good\n"
                       "begin bad 0.1\n"
                       "mod bad recorder good int 1 384 1 -\n"
                       "mod - rec_f bad no.such\n"
                       "end bad\n";
    sc_t *sched;

    ASSERT_EQ(-1, test_disk_load(cfg, sizeof(cfg) - 1));
    ASSERT_EQ(IDENTITY_LOAD_STOP_LINK, identity_get_load_state());
    sched = sc_get("good");
    sc_trigger(sched);
    sc_trigger(sched);
    rtos_delay(1100);
    CHECK_CALL(recorder_test_read("/int/rec/00001.nfrec"));
    ASSERT_EQ(2, recorder_test_rec.count);
    ASSERT_STR_EQ("@n", recorder_test_rec.channels[0].name);
    ASSERT_EQ(FR_NO_FILE, f_stat("/int/rec/00002.nfrec", &(FILINFO) {0}));

    /* Ends the recording */
    recorder_test_write_mode = RECORDER_TEST_WRITE_FAIL;
    sc_trigger(sched);
    CHECK_CALL(recorder_test_expect_log("[recorder error]: Cannot write /int/rec/00001.nfrec, error 12\n", 1));
    PASS();
}

/**
 * Loads a stage with a schedule and the given lines, and checks the reason of the stop
 */
static enum greatest_test_res recorder_test_reject(
    const char *lines,
    const char *reason)
{
    static int count;
    char cfg[2048];
    int len;

    /* The lines name the schedule s */
    len = snprintf(
        cfg,
        sizeof(cfg),
        "begin e 0.1\n%svar n int 0\nvar f float 0\n%send e\n",
        (count == 0) ? "sch s 0\nmod - sch_manual s 100\n" : "",
        lines);
    count++;
    ASSERT_EQ(-1, test_disk_load(cfg, (size_t) len));
    ASSERT_STR_EQ(reason, identity_get_load_reason());
    PASS();
}

TEST recorder_test_errors(
    void)
{
    /* The load does not access the disk */
    static const disk_driver_t read_only = {.read_only = true};
    char lines[2048];
    int len;

    CHECK_CALL(recorder_test_reject("mod - recorder s int 1 384 1 -\n", "No recorder name"));
    CHECK_CALL(recorder_test_reject("mod rec recorder s int 1 384 1 -\n", "Dup recorder rec"));
    CHECK_CALL(recorder_test_reject("mod e1 recorder s ext 1 384 1 -\n", "Unknown disk ext"));
    CHECK_CALL(recorder_test_reject("mod e1 recorder s int 0 384 1 -\n", "Channels 0, 1<=x<=255"));
    CHECK_CALL(recorder_test_reject("mod e1 recorder s int 256 384 1 -\n", "Channels 256, 1<=x<=255"));
    CHECK_CALL(recorder_test_reject("mod e1 recorder s int 1 383 1 -\n", "Buffer 383, min 384"));
    CHECK_CALL(recorder_test_reject("mod e1 recorder s int 255 32895 1 -\n", "Buffer 32895, min 32896"));
    CHECK_CALL(recorder_test_reject("mod e1 recorder s int 1 384 0 -\n", "Decimation 0, min 1"));
    CHECK_CALL(recorder_test_reject("mod e1 recorder s int 1 384 1 @n\n", "Cannot init recorder"));
    CHECK_CALL(recorder_test_reject("mod - rec_i none @n\n", "Unknown recorder none"));
    CHECK_CALL(recorder_test_reject("mod - rec_i rec @n\n", "Recorder rec started"));
    /* Without channels, it is started all the same */
    CHECK_CALL(recorder_test_reject("mod - rec_i empty @n\n", "Recorder empty started"));
    CHECK_CALL(
        recorder_test_reject("mod e2 recorder s int 1 384 1 -\nmod - rec_i e2 @n\nmod - rec_f e2 @f\n", "Channels >1"));
    CHECK_CALL(recorder_test_reject(
        "mod e3 recorder s int 2 512 1 -\nmod - rec_i e3 @n\nmod - rec_i e3 @n\n", "Dup channel @n"));
    CHECK_CALL(recorder_test_reject("mod e4 recorder s int 2 512 1 -\nmod - rec_f e4 @n\n", "Cannot init rec_f"));
    len = snprintf(
        lines, sizeof(lines), "mod e5 recorder s int 1 384 1 -\nmod - rec_f e5 %sx\n", RECORDER_TEST_NAME_64);
    ASSERT(len < (int) sizeof(lines));
    CHECK_CALL(recorder_test_reject(lines, "Channel name >64B"));

    len = snprintf(
        lines,
        sizeof(lines),
        "sch %sx 0\nmod e6 recorder %sx int 1 384 1 -\n",
        RECORDER_TEST_NAME_64,
        RECORDER_TEST_NAME_64);
    ASSERT(len < (int) sizeof(lines));
    CHECK_CALL(recorder_test_reject(lines, "Sch name >64B"));
    ASSERT_EQ(0, disk_access_register(&read_only, "ro", NULL));
    CHECK_CALL(recorder_test_reject("mod e7 recorder s ro 1 384 1 -\n", "Read-only disk ro"));
    PASS();
}

/* The recorder without channels says so at the start of its stage, and its `run` true starts nothing */
TEST recorder_test_empty(
    void)
{
    recorder_test_trigger(3);
    rtos_delay(5);
    ASSERT_EQ(0, recorder_test_log_lines);
    ASSERT_EQ(FR_NO_PATH, f_stat("/int/rec/00001.nfrec", &(FILINFO) {0}));
    PASS();
}

/**
 * Writes a record of 300 samples with a gap to path on the host
 */
static enum greatest_test_res recorder_test_out(
    const char *path)
{
    uint32_t size;
    FILE *out;

    *recorder_test_n = -1;
    *recorder_test_run = true;
    recorder_test_write_mode = RECORDER_TEST_WRITE_BLOCK;
    recorder_test_trigger(RECORDER_TEST_RING + 50);
    recorder_test_write_mode = RECORDER_TEST_WRITE_OK;
    rtos_delay(20);
    recorder_test_trigger(97);
    *recorder_test_run = false;
    recorder_test_trigger(1);
    CHECK_CALL(recorder_test_expect_log("recorded /int/rec/00001.nfrec: 300 samples, 50 dropped\n", 1));
    CHECK_CALL(recorder_test_read("/int/rec/00001.nfrec"));
    size = recorder_test_size("/int/rec/00001.nfrec");
    out = fopen(path, "wb");
    ASSERT(out != NULL);
    ASSERT_EQ(size, fwrite(recorder_test_data, 1, size, out));
    ASSERT_EQ(0, fclose(out));
    PASS();
}

TEST recorder_test_host_file(
    void)
{
    const char *path = getenv("RECORDER_TEST_OUT");

    if (path == NULL) {
        SKIPm("RECORDER_TEST_OUT not set");
    }
    CHECK_CALL(recorder_test_out(path));
    PASS();
}

SUITE(recorder_test_suite)
{
    SET_SETUP(recorder_test_setup, NULL);
    SET_TEARDOWN(recorder_test_teardown, NULL);
    RUN_TEST(recorder_test_empty);
    RUN_TEST(recorder_test_file);
    RUN_TEST(recorder_test_two);
    RUN_TEST(recorder_test_decimation);
    RUN_TEST(recorder_test_both);
    RUN_TEST(recorder_test_numbers);
    RUN_TEST(recorder_test_overflow);
    RUN_TEST(recorder_test_drain);
    RUN_TEST(recorder_test_restart);
    RUN_TEST(recorder_test_restart_decimation);
    RUN_TEST(recorder_test_sync);
    RUN_TEST(recorder_test_write_error);
    RUN_TEST(recorder_test_card_removed);
    RUN_TEST(recorder_test_full);
    RUN_TEST(recorder_test_export);
    RUN_TEST(recorder_test_protected);
    RUN_TEST(recorder_test_host_file);
    /* These load configurations of their own */
    RUN_TEST(recorder_test_load_dir);
    RUN_TEST(recorder_test_load_dir_error);
    RUN_TEST(recorder_test_always);
    RUN_TEST(recorder_test_degraded);
    RUN_TEST(recorder_test_errors);
}

GREATEST_MAIN_DEFS();

/**
 * Loads the configuration, and finds its values
 */
static bool recorder_test_start(
    void)
{
    static const disk_driver_t driver = {
        .read_only = false,
        .initialize = recorder_test_initialize,
        .is_ready = recorder_test_is_ready,
        .read = recorder_test_read_sectors,
        .write = recorder_test_write,
        .sync = recorder_test_disk_sync,
        .get_sector_count = test_disk_get_sector_count,
    };
    static log_output_t output;

    if (!test_disk_start_driver(&driver)) {
        return false;
    }
    recorder_test_disk = disk_access_get("int");
    recorder_test_other = file_alloc();
    disk_access_allow_export(recorder_test_disk);
    log_register(&output, recorder_test_log_handler, NULL);
    if (test_disk_load(recorder_test_cfg, sizeof(recorder_test_cfg) - 1) != 0) {
        fprintf(stderr, "[test error]: Cannot load: %s\n", identity_get_load_reason());
        return false;
    }
    rtos_delay(5);
    if (strcmp(recorder_test_log, "[recorder error]: No channels empty\n") != 0) {
        fprintf(stderr, "[test error]: Unexpected log: %s\n", recorder_test_log);
        return false;
    }
    recorder_test_sched = sc_get("fast");
    recorder_test_x = param_get_value_ptr(param_get("x"));
    recorder_test_b = param_get_value_ptr(param_get("b"));
    recorder_test_n = param_get_value_ptr(param_get("n"));
    recorder_test_run = param_get_value_ptr(param_get("run"));
    recorder_test_run_wide = param_get_value_ptr(param_get("run_wide"));
    return true;
}

static void recorder_test_task(
    void *storage)
{
    if (!recorder_test_start()) {
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(recorder_test_suite);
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
    fault_monitor_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, recorder_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
