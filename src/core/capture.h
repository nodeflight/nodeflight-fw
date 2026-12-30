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
 * Capture: samples of module outputs and parameters, taken by a tap on a schedule and read by a task of low priority.
 *
 * A capture has two parts, both owned by the caller. The buffer (capture_buffer_t) holds all memory, allocated once: the
 * channels and a ring of 32-bit words. A run (capture_run_t) fills the ring from capture_start() to capture_stop(). It
 * allocates nothing, so runs on one buffer follow each other, also on other schedules.
 *
 * The schedule task writes the ring and one task reads it, without a lock. A full ring drops the new sample; the gap in
 * the sample numbers shows it.
 */

#pragma once

#include "core/link.h"
#include "core/model_time.h"
#include "core/scheduler.h"
#include "integration/rtos.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct capture_sample_s capture_sample_t;
typedef struct capture_channel_s capture_channel_t;
typedef struct capture_buffer_s capture_buffer_t;
typedef struct capture_config_s capture_config_t;
typedef struct capture_run_s capture_run_t;

/**
 * A sample in the ring
 */
struct capture_sample_s {
    /*
     * Counts the sampled runs of the schedule from 0, one per decimation runs, dropped samples included. Wraps after
     * 2^32 - 1.
     */
    uint32_t number;
    /*
     * Time from the start of the run of the previous stored sample to the start of the run of this one, 0 for the first
     * sample. After a gap it covers the dropped samples too, so the sum of the times stays the time since the first
     * sample. Valid below 2^32 us, about 71 minutes.
     */
    uint32_t time_us;
    /* One word per channel, as param_value_to_word() */
    uint32_t values[];
};

struct capture_channel_s {
    /* LK_TYPE_NULL: not set */
    lk_type_t type;
    /* float *, bool * or int32_t *, by the type */
    const void *value;
};

struct capture_buffer_s {
    uint32_t *ring;
    uint32_t ring_words;
    capture_channel_t *channels;
    uint8_t channel_max;
};

struct capture_config_s {
    sc_t *sched;
    /* Runs of the schedule per sample, from 1 */
    uint32_t decimation;
    /* The first channel_count channels of the buffer, all set */
    uint8_t channel_count;
    /* Waiting samples at which the reader gets a notification RTOS_NOTIFY_EVENT; below the samples the ring holds */
    uint16_t batch;
    rtos_task_t *reader;
};

/* Not to be accessed directly; the address stays the same from capture_start() to capture_stop() */
struct capture_run_s {
    const capture_buffer_t *buffer;
    capture_config_t config;
    sc_tap_t tap;
    /* Written by the schedule task: runs up to the next sample, its number, and the start of the last stored one */
    uint32_t left;
    uint32_t number;
    model_time_t last;
    /*
     * Positions in the ring, in words: the next sample to write, moved by the schedule task, and the next to read, moved
     * by the reader. Equal for an empty ring, so one sample of the ring stays free.
     */
    volatile uint32_t head;
    volatile uint32_t tail;
};

/**
 * Returns the size of a sample in the ring, in words
 */
static inline uint32_t capture_sample_words(
    uint8_t channel_count)
{
    return sizeof(capture_sample_t) / sizeof(uint32_t) + channel_count;
}

/**
 * Allocates the memory of a capture, at least 2 samples of channel_max channels
 *
 * @param bytes size of the ring, rounded down to a multiple of 4
 * @return 0, or -1 when it does not fit
 */
__attribute__((warn_unused_result)) int capture_buffer_init(
    capture_buffer_t *buffer,
    uint8_t channel_max,
    uint32_t bytes);

/**
 * Unsets every channel; the buffer has no run
 */
void capture_buffer_clear(capture_buffer_t *buffer);

/**
 * Returns true for the types that a channel can have: float, bool and int, not a permit to arm or a heartbeat
 */
bool capture_has_type(lk_type_t type);

/**
 * Sets the source of a channel below channel_max, as from lk_find(), of a type of capture_has_type(); the buffer has no
 * run
 */
void capture_set_channel(
    capture_buffer_t *buffer,
    uint8_t channel,
    lk_type_t type,
    const void *value);

/**
 * Sets the source of a channel below channel_max to a link, as lk_request(); the buffer has no run before the link
 * resolves
 *
 * @return 0, or -1 for a link that lk_request() rejects
 */
int capture_request_channel(
    capture_buffer_t *buffer,
    uint8_t channel,
    lk_type_t type,
    const char *name);

/**
 * Returns the number of channels set from channel 0 on without a gap
 */
uint8_t capture_get_channel_count(const capture_buffer_t *buffer);

/**
 * Starts a run with an empty ring, at sample number 0; the next run of the schedule gives the first sample
 *
 * The caller meets the conditions of sc_remove_tap(), here and in capture_stop().
 */
void capture_start(
    capture_run_t *run,
    const capture_buffer_t *buffer,
    const capture_config_t *config);

/**
 * Ends a run: the ring gets no sample after the return. The reader may read the waiting ones until the next
 * capture_start() on the buffer. Has no effect on a run that has ended
 */
void capture_stop(capture_run_t *run);

/**
 * Returns the number of samples due since the start, dropped ones included; final after capture_stop()
 */
uint32_t capture_get_number(const capture_run_t *run);

/**
 * Returns true if at least a batch of samples waits; called by the reader
 */
bool capture_has_batch(const capture_run_t *run);

/**
 * Returns the oldest waiting sample, valid until capture_release(), or NULL for an empty ring; called by the reader
 */
const capture_sample_t *capture_peek(const capture_run_t *run);

/**
 * Removes the sample of capture_peek() from the ring; called by the reader
 */
void capture_release(capture_run_t *run);
