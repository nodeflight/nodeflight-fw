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
 * Checks the capture of samples: the order of the ring, a full ring, decimation, the times, and runs that follow each
 * other. The tests run in a task of the RTOS below the schedules, as the reader on a device: a trigger returns after the
 * run. One test reads while a task above the reader and below the schedule triggers the runs, so that runs interrupt the
 * reader at any point.
 */

#include "core/capture.h"
#include "core/identity.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CAPTURE_TEST_CHANNELS 3
/* Words of a sample: number, time, 3 values */
#define CAPTURE_TEST_SAMPLE (2 + CAPTURE_TEST_CHANNELS)
/* 8 samples and 3 words that hold none; one sample stays free */
#define CAPTURE_TEST_RING_BYTES ((8 * CAPTURE_TEST_SAMPLE + 3) * 4)
#define CAPTURE_TEST_CAPACITY   7

static sc_t *capture_test_a;
static sc_t *capture_test_b;

static capture_buffer_t capture_test_buffer;
static capture_run_t capture_test_run;

/* The sources of the channels */
static float capture_test_f;
static bool capture_test_b_value;
static int32_t capture_test_i;

/* Client of both schedules: the values of run n are n / 2, n odd, and -n */
static int32_t capture_test_runs;

static void capture_test_client_init(
    float period_sec,
    void *storage)
{
}

static void capture_test_client_run(
    void *storage)
{
    capture_test_f = (float) capture_test_runs * 0.5f;
    capture_test_b_value = (capture_test_runs & 1) != 0;
    capture_test_i = -capture_test_runs;
    capture_test_runs++;
}

static void capture_test_start(
    sc_t *sched,
    uint32_t decimation,
    uint8_t channel_count,
    uint16_t batch)
{
    const capture_config_t config = {
        .sched = sched,
        .decimation = decimation,
        .channel_count = channel_count,
        .batch = batch,
        .reader = rtos_task_current(),
    };

    capture_test_runs = 0;
    capture_buffer_clear(&capture_test_buffer);
    capture_set_channel(&capture_test_buffer, 0, LK_TYPE_FLOAT, &capture_test_f);
    capture_set_channel(&capture_test_buffer, 1, LK_TYPE_BOOL, &capture_test_b_value);
    capture_set_channel(&capture_test_buffer, 2, LK_TYPE_INT, &capture_test_i);
    rtos_task_notify_clear(RTOS_NOTIFY_EVENT, UINT32_MAX);
    rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, 0);
    capture_start(&capture_test_run, &capture_test_buffer, &config);
}

static void capture_test_trigger(
    sc_t *sched,
    int count)
{
    while (count-- > 0) {
        sc_trigger(sched);
    }
}

/**
 * Returns true if a notification of the capture is pending, and takes it
 */
static bool capture_test_notified(
    void)
{
    return rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, 0);
}

/**
 * Checks the next sample, with its number and the values of run n
 */
static enum greatest_test_res capture_test_check(
    uint32_t number,
    int32_t n)
{
    const capture_sample_t *sample = capture_peek(&capture_test_run);
    float f = (float) n * 0.5f;
    uint32_t word;

    ASSERT(sample != NULL);
    ASSERT_EQ_FMT(number, sample->number, "%u");
    memcpy(&word, &f, sizeof(word));
    ASSERT_EQ_FMT(word, sample->values[0], "0x%08x");
    ASSERT_EQ_FMT((uint32_t) (n & 1), sample->values[1], "%u");
    ASSERT_EQ_FMT((uint32_t) -n, sample->values[2], "0x%08x");
    PASS();
}

/**
 * Checks the next sample as capture_test_check(), and removes it
 */
static enum greatest_test_res capture_test_expect(
    uint32_t number,
    int32_t n)
{
    CHECK_CALL(capture_test_check(number, n));
    capture_release(&capture_test_run);
    PASS();
}

/* Fills and drains more samples than the ring holds, from 1 up to all of its capacity at a time */
TEST capture_test_wrap(
    void)
{
    uint32_t written = 0;
    uint32_t read = 0;
    uint32_t fill;
    uint32_t i;

    capture_test_start(capture_test_a, 1, CAPTURE_TEST_CHANNELS, 2);
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    for (i = 0; i < 100; i++) {
        fill = 1 + i % CAPTURE_TEST_CAPACITY;
        capture_test_trigger(capture_test_a, (int) fill);
        written += fill;
        while (read < written) {
            CHECK_CALL(capture_test_expect(read, (int32_t) read));
            read++;
        }
        ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    }
    capture_stop(&capture_test_run);
    PASS();
}

/* 2^32 samples, which take 6 days at 8 kHz: the number starts again at 0, also in a gap */
TEST capture_test_number_wrap(
    void)
{
    capture_test_start(capture_test_a, 1, CAPTURE_TEST_CHANNELS, 2);
    capture_test_run.number = UINT32_MAX - 2;
    capture_test_trigger(capture_test_a, CAPTURE_TEST_CAPACITY + 2);
    for (uint32_t i = 0; i < CAPTURE_TEST_CAPACITY; i++) {
        CHECK_CALL(capture_test_expect(UINT32_MAX - 2 + i, (int32_t) i));
    }
    capture_test_trigger(capture_test_a, 1);
    CHECK_CALL(capture_test_expect(UINT32_MAX - 2 + CAPTURE_TEST_CAPACITY + 2, CAPTURE_TEST_CAPACITY + 2));
    capture_stop(&capture_test_run);
    PASS();
}

/**
 * A full ring keeps its samples and drops the new ones; the number after the gap counts them
 *
 * @verifies nffwmgt-val-2@1
 */
TEST capture_test_full(
    void)
{
    uint32_t i;

    capture_test_start(capture_test_a, 1, CAPTURE_TEST_CHANNELS, 2);
    /* From a position inside the ring, so the gap is not at its start */
    capture_test_trigger(capture_test_a, 3);
    for (i = 0; i < 3; i++) {
        CHECK_CALL(capture_test_expect(i, (int32_t) i));
    }
    ASSERT_EQ(0, capture_get_waiting(&capture_test_run));
    ASSERT_EQ(CAPTURE_TEST_CAPACITY, capture_get_capacity(&capture_test_buffer));
    capture_test_trigger(capture_test_a, CAPTURE_TEST_CAPACITY + 5);
    ASSERT_EQ(CAPTURE_TEST_CAPACITY, capture_get_waiting(&capture_test_run));
    CHECK_CALL(capture_test_expect(3, 3));
    ASSERT_EQ(CAPTURE_TEST_CAPACITY - 1, capture_get_waiting(&capture_test_run));
    /* One place is free again */
    capture_test_trigger(capture_test_a, 2);
    for (i = 4; i < 3 + CAPTURE_TEST_CAPACITY; i++) {
        CHECK_CALL(capture_test_expect(i, (int32_t) i));
    }
    CHECK_CALL(capture_test_expect(3 + CAPTURE_TEST_CAPACITY + 5, 3 + CAPTURE_TEST_CAPACITY + 5));
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    capture_stop(&capture_test_run);
    PASS();
}

/* The first run gives a sample, then every third; the numbers count samples, not runs */
TEST capture_test_decimation(
    void)
{
    uint32_t i;

    capture_test_start(capture_test_a, 3, CAPTURE_TEST_CHANNELS, 2);
    capture_test_trigger(capture_test_a, 1);
    CHECK_CALL(capture_test_expect(0, 0));
    capture_test_trigger(capture_test_a, 2);
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    capture_test_trigger(capture_test_a, 13);
    for (i = 1; i <= 5; i++) {
        CHECK_CALL(capture_test_expect(i, (int32_t) i * 3));
    }
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    capture_stop(&capture_test_run);
    PASS();
}

/* A sample of fewer channels is shorter, so the ring holds more of them */
TEST capture_test_channel_count(
    void)
{
    const capture_sample_t *sample;
    uint32_t i;
    float f;

    capture_test_start(capture_test_a, 1, 1, 2);
    capture_test_trigger(capture_test_a, 100);
    /* 43 words in samples of 3 words */
    for (i = 0; i < 13; i++) {
        sample = capture_peek(&capture_test_run);
        ASSERT(sample != NULL);
        ASSERT_EQ(i, sample->number);
        memcpy(&f, &sample->values[0], sizeof(f));
        ASSERT_EQ((float) i * 0.5f, f);
        capture_release(&capture_test_run);
    }
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    capture_stop(&capture_test_run);
    PASS();
}

/* Samples waiting at a stop are gone after the next start, which counts from 0 on the other schedule */
TEST capture_test_restart(
    void)
{
    capture_test_start(capture_test_a, 1, CAPTURE_TEST_CHANNELS, 2);
    capture_test_trigger(capture_test_a, 5);
    CHECK_CALL(capture_test_expect(0, 0));
    capture_stop(&capture_test_run);

    capture_test_start(capture_test_b, 1, CAPTURE_TEST_CHANNELS, 2);
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    capture_test_trigger(capture_test_a, 4);
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    capture_test_trigger(capture_test_b, 2);
    CHECK_CALL(capture_test_expect(0, 4));
    CHECK_CALL(capture_test_expect(1, 5));
    capture_stop(&capture_test_run);

    capture_test_trigger(capture_test_b, 3);
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    PASS();
}

/**
 * Removes the next sample and returns its time
 */
static uint32_t capture_test_time(
    void)
{
    uint32_t time_us = capture_peek(&capture_test_run)->time_us;

    capture_release(&capture_test_run);
    return time_us;
}

/* The times add up to the time since the first sample, across a gap too */
TEST capture_test_times(
    void)
{
    model_time_t before;
    model_time_t after_first;
    model_time_t before_last;
    model_time_t after;
    uint32_t sum = 0;
    uint32_t i;

    capture_test_start(capture_test_a, 1, CAPTURE_TEST_CHANNELS, 2);
    /* The time from the start to the first run does not count */
    rtos_delay(5);
    before = model_time_now();
    capture_test_trigger(capture_test_a, 1);
    after_first = model_time_now();
    rtos_delay(10);
    capture_test_trigger(capture_test_a, CAPTURE_TEST_CAPACITY + 3);
    ASSERT_EQ(0, capture_test_time());
    ASSERT_GTE(capture_peek(&capture_test_run)->time_us, 9000);
    for (i = 1; i < CAPTURE_TEST_CAPACITY; i++) {
        sum += capture_test_time();
    }
    ASSERT_EQ(NULL, capture_peek(&capture_test_run));
    rtos_delay(10);
    before_last = model_time_now();
    capture_test_trigger(capture_test_a, 1);
    after = model_time_now();
    ASSERT_EQ(CAPTURE_TEST_CAPACITY + 4, capture_peek(&capture_test_run)->number);
    ASSERT_GTE(capture_peek(&capture_test_run)->time_us, 9000);
    sum += capture_test_time();
    ASSERT_GTE(sum, model_time_elapsed_us(before_last, after_first));
    ASSERT_GTE(model_time_elapsed_us(after, before), sum);
    capture_stop(&capture_test_run);
    PASS();
}

/* The reader gets one notification as a batch fills, not one per sample */
TEST capture_test_batch(
    void)
{
    int i;

    capture_test_start(capture_test_a, 1, CAPTURE_TEST_CHANNELS, 4);
    /* Over several turns of the ring */
    for (i = 0; i < 20; i++) {
        capture_test_trigger(capture_test_a, 3);
        ASSERT_FALSE(capture_has_batch(&capture_test_run));
        ASSERT_FALSE(capture_test_notified());
        capture_test_trigger(capture_test_a, 1);
        ASSERT(capture_has_batch(&capture_test_run));
        ASSERT(capture_test_notified());
        capture_test_trigger(capture_test_a, 1);
        ASSERT(capture_has_batch(&capture_test_run));
        ASSERT_FALSE(capture_test_notified());
        while (capture_peek(&capture_test_run) != NULL) {
            capture_release(&capture_test_run);
        }
    }
    capture_stop(&capture_test_run);
    PASS();
}

TEST capture_test_channels_set(
    void)
{
    capture_buffer_clear(&capture_test_buffer);
    ASSERT_EQ(0, capture_get_channel_count(&capture_test_buffer));
    capture_set_channel(&capture_test_buffer, 0, LK_TYPE_INT, &capture_test_i);
    capture_set_channel(&capture_test_buffer, 2, LK_TYPE_INT, &capture_test_i);
    ASSERT_EQ(1, capture_get_channel_count(&capture_test_buffer));
    capture_set_channel(&capture_test_buffer, 1, LK_TYPE_INT, &capture_test_i);
    ASSERT_EQ(3, capture_get_channel_count(&capture_test_buffer));
    PASS();
}

/* Samples that the reader holds while the writer runs */
#define CAPTURE_TEST_HELD 300
/* For the whole test, which takes less than a second. Real time: it also ends the waits if the ticks stop */
#define CAPTURE_TEST_LIMIT_SEC 30
/* Above the reader, below the schedules */
#define CAPTURE_TEST_WRITER_TASK "writer", 256, 3

static volatile bool capture_test_writer_stop;
static volatile bool capture_test_writer_done;
/* Each one is complete when the reader sees it: the reader does not run during a round */
static volatile uint32_t capture_test_writer_rounds;

/* Interrupts the reader each tick, with runs that fill the ring in turns to a part and beyond its end */
static void capture_test_writer(
    void *storage)
{
    int burst = 0;

    while (!capture_test_writer_stop) {
        capture_test_trigger(capture_test_a, 1 + burst);
        burst = (burst + 1) % (CAPTURE_TEST_CAPACITY + 3);
        capture_test_writer_rounds++;
        rtos_delay(1);
    }
    capture_test_writer_done = true;
    rtos_task_suspend_self();
}

static time_t capture_test_seconds(
    void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec;
}

/**
 * Checks the next sample again and again, until a round of the writer has interrupted this, and once after it
 *
 * @param end in capture_test_seconds()
 */
static enum greatest_test_res capture_test_hold(
    uint32_t number,
    time_t end)
{
    uint32_t round = capture_test_writer_rounds;

    while (capture_test_writer_rounds == round) {
        CHECK_CALL(capture_test_check(number, (int32_t) number));
        ASSERTm("Writer does not run", capture_test_seconds() < end);
    }
    return capture_test_check(number, (int32_t) number);
}

/*
 * Every word belongs to the sample of the number, also if runs interrupt the reads. The test counts samples and rounds,
 * not ticks: a busy computer lets several ticks pass at once, with one round for all of them.
 */
TEST capture_test_preempted_reader(
    void)
{
    const time_t end = capture_test_seconds() + CAPTURE_TEST_LIMIT_SEC;
    const capture_sample_t *sample;
    uint32_t samples = 0;
    uint32_t next = 0;
    uint32_t number;
    uint32_t round;
    int held = 0;
    /* Samples to read at once before the next one is held, in turns none up to all */
    int fast = 0;

    capture_test_start(capture_test_a, 1, CAPTURE_TEST_CHANNELS, 2);
    static RTOS_TASK_MEMORY(RTOS_TASK_STACK_WORDS(CAPTURE_TEST_WRITER_TASK)) capture_test_writer_memory;
    rtos_task_create_system(
        NULL,
        &capture_test_writer_memory.tcb,
        capture_test_writer_memory.stack,
        capture_test_writer,
        NULL,
        CAPTURE_TEST_WRITER_TASK);
    while (held < CAPTURE_TEST_HELD) {
        round = capture_test_writer_rounds;
        sample = capture_peek(&capture_test_run);
        if (sample == NULL) {
            while (capture_test_writer_rounds == round) {
                ASSERTm("Writer does not run", capture_test_seconds() < end);
            }
            /* A round stores at least one sample in an empty ring */
            sample = capture_peek(&capture_test_run);
            ASSERT(sample != NULL);
        }
        number = sample->number;
        ASSERT_GTE(number, next);
        if (fast > 0) {
            fast--;
        } else {
            CHECK_CALL(capture_test_hold(number, end));
            held++;
            fast = held % (CAPTURE_TEST_CAPACITY + 1);
        }
        CHECK_CALL(capture_test_expect(number, (int32_t) number));
        next = number + 1;
        samples++;
    }
    capture_test_writer_stop = true;
    /* The writer has the higher priority, so this needs no delay, which would not end without ticks */
    while (!capture_test_writer_done) {
        ASSERTm("Writer does not end", capture_test_seconds() < end);
    }
    /* Each run counts, and the ring was full in some of them */
    ASSERT_EQ_FMT((uint32_t) capture_test_runs, capture_get_number(&capture_test_run), "%u");
    ASSERT_GT(capture_get_number(&capture_test_run), samples + CAPTURE_TEST_CAPACITY);
    capture_stop(&capture_test_run);
    PASS();
}

/* A failed test leaves its run; the tap of a run that has ended is in no schedule, so a second stop has no effect */
static void capture_test_teardown(
    void *storage)
{
    if (capture_test_run.buffer != NULL) {
        capture_stop(&capture_test_run);
    }
}

SUITE(capture_test_suite)
{
    SET_TEARDOWN(capture_test_teardown, NULL);
    RUN_TEST(capture_test_channels_set);
    RUN_TEST(capture_test_wrap);
    RUN_TEST(capture_test_number_wrap);
    RUN_TEST(capture_test_full);
    RUN_TEST(capture_test_decimation);
    RUN_TEST(capture_test_channel_count);
    RUN_TEST(capture_test_restart);
    RUN_TEST(capture_test_times);
    RUN_TEST(capture_test_batch);
    RUN_TEST(capture_test_preempted_reader);
}

GREATEST_MAIN_DEFS();

static void capture_test_task(
    void *storage)
{
    char reason[IDENTITY_REASON_SIZE];

    capture_test_a = sc_define("a", 0);
    capture_test_b = sc_define("b", 1);
    sc_configure_source(capture_test_a, 0.001f);
    sc_configure_source(capture_test_b, 0.001f);
    RTOS_ASSERT(sc_register_client(capture_test_a, capture_test_client_init, capture_test_client_run, NULL) == 0);
    RTOS_ASSERT(sc_register_client(capture_test_b, capture_test_client_init, capture_test_client_run, NULL) == 0);
    if (sc_start(reason) < 0) {
        fprintf(stderr, "[test error]: Cannot start schedules: %s\n", reason);
        exit(EXIT_FAILURE);
    }
    RTOS_ASSERT(capture_buffer_init(&capture_test_buffer, CAPTURE_TEST_CHANNELS, CAPTURE_TEST_RING_BYTES) == 0);

    RUN_SUITE(capture_test_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, capture_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
