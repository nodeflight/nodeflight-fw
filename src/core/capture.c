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

#include "core/capture.h"

#include <stddef.h>

/**
 * Returns the position after the sample at pos: a sample is contiguous, and one that does not fit before the end of the
 * ring starts at 0
 */
static uint32_t capture_next(
    const capture_run_t *run,
    uint32_t pos)
{
    uint32_t words = capture_sample_words(run->config.channel_count);

    pos += words;
    return (pos + words > run->buffer->ring_words) ? 0 : pos;
}

/**
 * Returns the words of the samples from tail up to head
 */
static uint32_t capture_waiting_words(
    const capture_run_t *run,
    uint32_t head,
    uint32_t tail)
{
    uint32_t words = run->buffer->ring_words;

    if (head >= tail) {
        return head - tail;
    }
    /* The end of the ring that holds no whole sample is unused */
    return head + words - words % capture_sample_words(run->config.channel_count) - tail;
}

static uint32_t capture_batch_words(
    const capture_run_t *run)
{
    return run->config.batch * capture_sample_words(run->config.channel_count);
}

bool capture_has_type(
    lk_type_t type)
{
    return type == LK_TYPE_FLOAT || type == LK_TYPE_BOOL || type == LK_TYPE_INT;
}

static uint32_t capture_channel_word(
    const capture_channel_t *channel)
{
    /* A float and an int are read as their 32-bit pattern, in one load */
    return (channel->type == LK_TYPE_BOOL) ? *(const bool *) channel->value : *(const uint32_t *) channel->value;
}

/**
 * Stores a sample in the ring, or drops it if the ring is full
 */
static void capture_store(
    capture_run_t *run,
    uint32_t number,
    model_time_t start)
{
    const capture_channel_t *channels = run->buffer->channels;
    uint32_t head = run->head;
    uint32_t next = capture_next(run, head);
    uint32_t tail = run->tail;
    capture_sample_t *sample;
    uint8_t i;

    if (next == tail) {
        if (run->config.fault_lost != NULL) {
            fault_monitor_report(run->config.fault_lost);
        }
        return;
    }
    /* The reader has left the sample before it moved tail, and reads this one after head has moved */
    rtos_compiler_barrier();
    sample = (capture_sample_t *) &run->buffer->ring[head];
    sample->number = number;
    sample->time_us = (uint32_t) model_time_elapsed_us(start, run->last);
    for (i = 0; i < run->config.channel_count; i++) {
        sample->values[i] = capture_channel_word(&channels[i]);
    }
    run->last = start;
    rtos_compiler_barrier();
    run->head = next;

    /*
     * Once per batch, not per sample: each store adds one sample, so the count passes the batch at this value. A reader
     * that sees less before this store finds the notification pending when it waits.
     */
    if (capture_waiting_words(run, next, tail) == capture_batch_words(run)) {
        rtos_task_notify(run->config.reader, RTOS_NOTIFY_EVENT, 1);
    }
}

static void capture_tap(
    model_time_t start,
    void *storage)
{
    capture_run_t *run = storage;

    if (--run->left == 0) {
        run->left = run->config.decimation;
        capture_store(run, run->number++, start);
    }
}

/* The first run of the schedule, which has no stored sample before it */
static void capture_tap_first(
    model_time_t start,
    void *storage)
{
    capture_run_t *run = storage;

    run->last = start;
    run->tap.run = capture_tap;
    capture_tap(start, storage);
}

int capture_buffer_init(
    capture_buffer_t *buffer,
    uint8_t channel_max,
    uint32_t bytes)
{
    buffer->ring_words = bytes / sizeof(uint32_t);
    buffer->channel_max = channel_max;
    /* Zeroed: every channel is LK_TYPE_NULL */
    if (rtos_alloc((void **) &buffer->ring, buffer->ring_words * sizeof(uint32_t)) < 0 ||
        rtos_alloc((void **) &buffer->channels, channel_max * sizeof(capture_channel_t)) < 0) {
        return -1;
    }
    return 0;
}

void capture_buffer_clear(
    capture_buffer_t *buffer)
{
    uint8_t i;

    for (i = 0; i < buffer->channel_max; i++) {
        buffer->channels[i].type = LK_TYPE_NULL;
    }
}

void capture_set_channel(
    capture_buffer_t *buffer,
    uint8_t channel,
    lk_type_t type,
    const void *value)
{
    buffer->channels[channel] = (capture_channel_t) {
        .type = type,
        .value = value,
    };
}

int capture_request_channel(
    capture_buffer_t *buffer,
    uint8_t channel,
    lk_type_t type,
    const char *name)
{
    if (!capture_has_type(type)) {
        return -1;
    }
    capture_set_channel(buffer, channel, type, NULL);
    return lk_request(name, type, (const void **) &buffer->channels[channel].value);
}

uint8_t capture_get_channel_count(
    const capture_buffer_t *buffer)
{
    uint8_t count = 0;

    while (count < buffer->channel_max && buffer->channels[count].type != LK_TYPE_NULL) {
        count++;
    }
    return count;
}

void capture_start(
    capture_run_t *run,
    const capture_buffer_t *buffer,
    const capture_config_t *config)
{
    *run = (capture_run_t) {
        .buffer = buffer,
        .config = *config,
        .tap =
            {
                .run = capture_tap_first,
                .storage = run,
            },
        .left = 1,
    };
    sc_add_tap(config->sched, &run->tap);
}

void capture_stop(
    capture_run_t *run)
{
    sc_remove_tap(run->config.sched, &run->tap);
}

uint32_t capture_get_number(
    const capture_run_t *run)
{
    return run->number;
}

uint32_t capture_get_waiting(
    const capture_run_t *run)
{
    return capture_waiting_words(run, run->head, run->tail) / capture_sample_words(run->config.channel_count);
}

uint32_t capture_get_capacity(
    const capture_buffer_t *buffer)
{
    /* One sample of the ring stays free */
    return buffer->ring_words / capture_sample_words(capture_get_channel_count(buffer)) - 1;
}

bool capture_has_batch(
    const capture_run_t *run)
{
    return capture_waiting_words(run, run->head, run->tail) >= capture_batch_words(run);
}

const capture_sample_t *capture_peek(
    const capture_run_t *run)
{
    uint32_t tail = run->tail;

    if (run->head == tail) {
        return NULL;
    }
    rtos_compiler_barrier();
    return (const capture_sample_t *) &run->buffer->ring[tail];
}

void capture_release(
    capture_run_t *run)
{
    uint32_t next = capture_next(run, run->tail);

    /* The schedule task overwrites the sample once tail has moved */
    rtos_compiler_barrier();
    run->tail = next;
}
