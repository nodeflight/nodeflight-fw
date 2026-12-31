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

#include "simulation/sim_file_out.h"
#include "simulation/sim_batch.h"
#include "simulation/sim_out.h"

#include "core/capture.h"
#include "core/identity.h"
#include "lib/nfrec.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "integration/rtos.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

/* Holds any part of a file: a sample of 255 channels takes 1028 bytes */
#define SIM_FILE_OUT_BUFFER_SIZE 4096

/* One run gives one sample; a module can trigger a schedule more than once during a run of the driver */
#define SIM_FILE_OUT_SAMPLES 16

#define SIM_FILE_OUT_SUFFIX ".nfrec"

struct sim_file_out_s {
    sim_file_out_t *next;
    const char *path;
    int fd;
    capture_buffer_t capture;
    capture_run_t run;
    /* Bytes of the buffer that are not written */
    uint32_t len;
    uint8_t buffer[SIM_FILE_OUT_BUFFER_SIZE];
};

/**
 * Returns the path of the record of a schedule
 *
 * A byte of the name other than a letter, a digit, `_`, `-` and `.` becomes `%` and two hexadecimal digits, as a `/`
 * would name a directory.
 */
static char *sim_file_out_path(
    const char *dir,
    const char *sched)
{
    static const char digits[] = "0123456789abcdef";
    char *path = sim_batch_malloc(strlen(dir) + 1 + 3 * strlen(sched) + sizeof(SIM_FILE_OUT_SUFFIX));
    char *cur = path + strlen(dir);

    memcpy(path, dir, strlen(dir));
    *cur++ = '/';
    for (; *sched != '\0'; sched++) {
        if ((*sched >= '0' && *sched <= '9') || (*sched >= 'A' && *sched <= 'Z') || (*sched >= 'a' && *sched <= 'z') ||
            *sched == '_' || *sched == '-' || *sched == '.') {
            *cur++ = *sched;
        } else {
            *cur++ = '%';
            *cur++ = digits[(uint8_t) *sched >> 4];
            *cur++ = digits[(uint8_t) *sched & 15];
        }
    }
    memcpy(cur, SIM_FILE_OUT_SUFFIX, sizeof(SIM_FILE_OUT_SUFFIX));
    return path;
}

static void sim_file_out_flush(
    sim_file_out_t *file)
{
    uint32_t pos = 0;
    ssize_t count;

    while (pos < file->len) {
        count = write(file->fd, &file->buffer[pos], file->len - pos);
        if (count >= 0) {
            pos += (uint32_t) count;
        } else if (errno != EINTR) {
            sim_batch_fail("io error", "Cannot write %s: %s", file->path, strerror(errno));
        }
    }
    file->len = 0;
}

/**
 * Returns room for size bytes at the end of the buffer
 */
static uint8_t *sim_file_out_reserve(
    sim_file_out_t *file,
    uint32_t size)
{
    if (file->len + size > SIM_FILE_OUT_BUFFER_SIZE) {
        sim_file_out_flush(file);
    }
    return &file->buffer[file->len];
}

static void sim_file_out_create(
    sim_file_out_t *file,
    const sim_file_in_t *inputs)
{
    struct stat st;

    if (stat(file->path, &st) == 0 && sim_file_in_has(inputs, &st)) {
        sim_batch_fail("config error", "Input and output %s", file->path);
    }
    file->fd = open(file->path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (file->fd < 0) {
        sim_batch_fail("io error", "Cannot open %s: %s", file->path, strerror(errno));
    }
}

/**
 * Returns the next recorded value of a schedule after out, the first one for NULL
 */
static const sim_out_t *sim_file_out_next_value(
    const sc_t *sched,
    const sim_out_t *out)
{
    do {
        out = sim_out_get_next(out);
    } while (out != NULL && sim_out_get_schedule(out) != sched);
    return out;
}

/**
 * Writes the head and the channels to the buffer, and sets the channels of the capture
 */
static void sim_file_out_put_head(
    sim_file_out_t *file,
    const sc_t *sched,
    uint8_t channel_count,
    uint32_t channels_size)
{
    nfrec_head_t head = {
        .period_sec = sc_get_period(sched),
        .decimation = 1,
        .channel_count = channel_count,
    };
    nfrec_channel_t channel;
    const uint8_t *build_id = NULL;
    const sim_out_t *out;
    uint8_t len = identity_get_build_id(&build_id);
    uint8_t i = 0;

    head.build_id_len = (len < NFREC_BUILD_ID_MAX) ? len : NFREC_BUILD_ID_MAX;
    if (len > 0) {
        memcpy(head.build_id, build_id, head.build_id_len);
    }
    /* Final, as the load has ended */
    memcpy(head.config_digest, identity_get_config_digest(), SHA256_SIZE);
    param_get_digest(head.param_digest);
    strcpy(head.schedule, sc_get_name(sched));

    file->len += nfrec_encode_head(sim_file_out_reserve(file, NFREC_HEAD_SIZE_MAX), &head, channels_size);
    for (out = sim_file_out_next_value(sched, NULL); out != NULL; out = sim_file_out_next_value(sched, out)) {
        channel.type = sim_out_get_type(out);
        strcpy(channel.name, sim_out_get_name(out));
        file->len += nfrec_encode_channel(sim_file_out_reserve(file, NFREC_CHANNEL_SIZE_MAX), &channel);
        capture_set_channel(&file->capture, i++, channel.type, sim_out_get_value_ptr(out));
    }
}

/**
 * Creates the record of a schedule, or returns NULL for a schedule without recorded values
 */
static sim_file_out_t *sim_file_out_open(
    const char *dir,
    const sim_file_in_t *inputs,
    sc_t *sched)
{
    const sim_out_t *out;
    sim_file_out_t *file;
    uint32_t channels_size = 0;
    uint32_t count = 0;
    uint32_t ring_size;

    for (out = sim_file_out_next_value(sched, NULL); out != NULL; out = sim_file_out_next_value(sched, out)) {
        channels_size += nfrec_channel_size(sim_out_get_name(out));
        count++;
    }
    if (count == 0) {
        return NULL;
    }
    if (count > UINT8_MAX) {
        sim_batch_fail("config error", "Channels >%d on schedule %s", UINT8_MAX, sc_get_name(sched));
    }
    if (strlen(sc_get_name(sched)) > NFREC_NAME_MAX) {
        sim_batch_fail("config error", "Schedule name >%dB: %s", NFREC_NAME_MAX, sc_get_name(sched));
    }

    file = sim_batch_malloc(sizeof(sim_file_out_t));
    file->path = sim_file_out_path(dir, sc_get_name(sched));
    /* capture_buffer_init() takes memory during the load only */
    ring_size = SIM_FILE_OUT_SAMPLES * nfrec_sample_size((uint8_t) count);
    file->capture = (capture_buffer_t) {
        .ring = sim_batch_malloc(ring_size),
        .ring_words = ring_size / sizeof(uint32_t),
        .channels = sim_batch_malloc(count * sizeof(capture_channel_t)),
        .channel_max = (uint8_t) count,
    };
    sim_file_out_create(file, inputs);
    sim_file_out_put_head(file, sched, (uint8_t) count, channels_size);
    capture_start(
        &file->run,
        &file->capture,
        &(const capture_config_t) {
            .sched = sched,
            .decimation = 1,
            .channel_count = (uint8_t) count,
            .batch = SIM_FILE_OUT_SAMPLES - 2,
            .reader = rtos_task_current(),
        });
    return file;
}

sim_file_out_t *sim_file_out_open_all(
    const char *dir,
    const sim_file_in_t *inputs)
{
    sim_file_out_t *files = NULL;
    sim_file_out_t *file;
    sc_t *sched;
    uint16_t i;

    for (i = 0; (sched = sc_get_by_index(i)) != NULL; i++) {
        file = sim_file_out_open(dir, inputs, sched);
        if (file != NULL) {
            file->next = files;
            files = file;
        }
    }
    return files;
}

void sim_file_out_drain_all(
    sim_file_out_t *files)
{
    sim_file_out_t *file;
    const capture_sample_t *sample;
    uint8_t channel_count;

    for (file = files; file != NULL; file = file->next) {
        channel_count = file->run.config.channel_count;
        while ((sample = capture_peek(&file->run)) != NULL) {
            file->len += nfrec_encode_sample(
                sim_file_out_reserve(file, nfrec_sample_size(channel_count)), sample, channel_count);
            capture_release(&file->run);
        }
    }
}

void sim_file_out_close_all(
    sim_file_out_t *files)
{
    sim_file_out_t *file;

    for (file = files; file != NULL; file = file->next) {
        sim_file_out_flush(file);
        if (close(file->fd) != 0) {
            sim_batch_fail("io error", "Cannot write %s: %s", file->path, strerror(errno));
        }
    }
}
