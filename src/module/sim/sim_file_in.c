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

#include "module/sim/sim_file_in.h"
#include "module/sim/sim_batch.h"

#include "core/nfrec.h"
#include "integration/rtos.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

/* Holds any part of a file: a sample of 255 channels takes 1028 bytes */
#define SIM_FILE_IN_BUFFER_SIZE 4096

typedef enum {
    /* The next sample waits for its time */
    SIM_FILE_IN_SAMPLE,
    /* No sample is left */
    SIM_FILE_IN_END,
} sim_file_in_tag_t;

struct sim_file_in_s {
    sim_file_in_t *next;
    const char *path;
    int fd;
    uint8_t channel_count;
    /* Per channel its type: a file is malformed also by a value that no input takes */
    lk_type_t *types;
    /* Per channel the input that it feeds, of the same type, or NULL */
    sim_in_t **targets;
    /* The bytes from pos to len of the buffer are read from the file and not used */
    uint32_t pos;
    uint32_t len;
    uint8_t buffer[SIM_FILE_IN_BUFFER_SIZE];
    sim_file_in_tag_t tag;
    union {
        /* SIM_FILE_IN_SAMPLE */
        struct {
            /* Since the first sample */
            uint64_t time_us;
            capture_sample_t *sample;
        } sample;
    } u;
};

/**
 * Makes size bytes from pos on available in the buffer
 *
 * @return the available bytes: less than size only at the end of the file
 */
static uint32_t sim_file_in_fill(
    sim_file_in_t *file,
    uint32_t size)
{
    ssize_t count;

    if (file->len - file->pos < size) {
        file->len -= file->pos;
        memmove(file->buffer, &file->buffer[file->pos], file->len);
        file->pos = 0;
        while (file->len < size) {
            count = read(file->fd, &file->buffer[file->len], SIM_FILE_IN_BUFFER_SIZE - file->len);
            if (count == 0) {
                break;
            }
            if (count > 0) {
                file->len += (uint32_t) count;
            } else if (errno != EINTR) {
                sim_batch_fail("io error", "Cannot read %s: %s", file->path, strerror(errno));
            }
        }
    }
    return file->len - file->pos;
}

/**
 * Ends the process unless status is OK
 */
static void sim_file_in_check(
    const sim_file_in_t *file,
    nfrec_status_t status)
{
    static const char *const text[] = {
        [NFREC_SHORT] = "Truncated header",
        [NFREC_BAD_MAGIC] = "Invalid magic",
        [NFREC_BAD_VERSION] = "Unsupported version",
        [NFREC_BAD_FIELD] = "Invalid header",
    };

    if (status != NFREC_OK) {
        sim_batch_fail("format error", "%s in %s", text[status], file->path);
    }
}

/**
 * Reads the head and the channels, and finds the inputs that the channels feed
 */
static void sim_file_in_read_head(
    sim_file_in_t *file)
{
    nfrec_head_t head;
    nfrec_channel_t channel;
    uint32_t samples;
    uint32_t used;
    uint32_t at;
    uint32_t i;

    at = sim_file_in_fill(file, NFREC_HEAD_SIZE_MAX);
    sim_file_in_check(file, nfrec_decode_head(&file->buffer[file->pos], at, &head, &used, &samples));
    file->pos += used;
    at = used;

    file->channel_count = head.channel_count;
    file->types = sim_batch_malloc(head.channel_count * sizeof(lk_type_t));
    file->targets = sim_batch_malloc(head.channel_count * sizeof(sim_in_t *));
    for (i = 0; i < head.channel_count; i++) {
        used = sim_file_in_fill(file, NFREC_CHANNEL_SIZE_MAX);
        sim_file_in_check(file, nfrec_decode_channel(&file->buffer[file->pos], used, &channel, &used));
        file->pos += used;
        at += used;
        file->types[i] = channel.type;
        file->targets[i] = sim_in_get_by_name(channel.name);
        if (file->targets[i] != NULL && channel.type != sim_in_get_type(file->targets[i])) {
            sim_batch_fail(
                "config error",
                "Invalid type of channel %s in %s, expected %s",
                channel.name,
                file->path,
                sim_in_get_type(file->targets[i]) == LK_TYPE_BOOL ? "bool" : "float");
        }
    }
    if (at > samples) {
        sim_file_in_check(file, NFREC_BAD_FIELD);
    }
    /* A later version of the format may add fields after the channels */
    while (at < samples) {
        if (sim_file_in_fill(file, 1) == 0) {
            sim_file_in_check(file, NFREC_SHORT);
        }
        file->pos++;
        at++;
    }
}

/**
 * Ends the process unless the values of the sample are OK
 */
static void sim_file_in_check_values(
    const sim_file_in_t *file,
    const capture_sample_t *sample,
    nfrec_status_t status)
{
    if (status != NFREC_OK) {
        sim_batch_fail("format error", "Invalid bool in sample %lu in %s", (unsigned long) sample->number, file->path);
    }
}

/**
 * Reads the next sample; a sample that the end of the file cuts does not count
 */
static void sim_file_in_read_sample(
    sim_file_in_t *file)
{
    capture_sample_t *sample = file->u.sample.sample;
    uint32_t size = nfrec_sample_size(file->channel_count);
    uint32_t last = sample->number;
    nfrec_status_t status;

    if (sim_file_in_fill(file, size) < size) {
        file->tag = SIM_FILE_IN_END;
        return;
    }
    status = nfrec_decode_sample(&file->buffer[file->pos], file->types, file->channel_count, sample);
    file->pos += size;
    file->u.sample.time_us += sample->time_us;
    /* The numbers rise, also across their wrap */
    if (sample->number - last - 1 >= INT32_MAX) {
        sim_batch_fail("format error", "Invalid sample number %lu in %s", (unsigned long) sample->number, file->path);
    }
    sim_file_in_check_values(file, sample, status);
}

/**
 * Reads the first sample, at time 0
 */
static void sim_file_in_read_first(
    sim_file_in_t *file)
{
    uint32_t size = nfrec_sample_size(file->channel_count);
    capture_sample_t *sample = sim_batch_malloc(size);
    nfrec_status_t status;

    if (sim_file_in_fill(file, size) < size) {
        sim_batch_fail("format error", "Missing sample in %s", file->path);
    }
    status = nfrec_decode_sample(&file->buffer[file->pos], file->types, file->channel_count, sample);
    file->pos += size;
    if (sample->time_us != 0) {
        sim_batch_fail("format error", "Invalid time of first sample in %s", file->path);
    }
    sim_file_in_check_values(file, sample, status);
    file->tag = SIM_FILE_IN_SAMPLE;
    file->u.sample.time_us = 0;
    file->u.sample.sample = sample;
}

sim_file_in_t *sim_file_in_open(
    sim_file_in_t *files,
    const char *path)
{
    sim_file_in_t *file = sim_batch_malloc(sizeof(sim_file_in_t));

    file->next = files;
    file->path = path;
    file->fd = open(path, O_RDONLY | O_CLOEXEC);
    if (file->fd < 0) {
        sim_batch_fail("io error", "Cannot open %s: %s", path, strerror(errno));
    }
    sim_file_in_read_head(file);
    sim_file_in_read_first(file);
    return file;
}

uint32_t sim_file_in_count_sources(
    const sim_file_in_t *files,
    const sim_in_t *in)
{
    const sim_file_in_t *file;
    uint32_t count = 0;
    uint32_t i;

    for (file = files; file != NULL; file = file->next) {
        for (i = 0; i < file->channel_count; i++) {
            if (file->targets[i] == in) {
                count++;
            }
        }
    }
    return count;
}

bool sim_file_in_has(
    const sim_file_in_t *files,
    const struct stat *st)
{
    const sim_file_in_t *file;
    struct stat own;

    for (file = files; file != NULL; file = file->next) {
        if (fstat(file->fd, &own) == 0 && own.st_dev == st->st_dev && own.st_ino == st->st_ino) {
            return true;
        }
    }
    return false;
}

static void sim_file_in_apply(
    const sim_file_in_t *file)
{
    const uint32_t *values = file->u.sample.sample->values;
    float value;
    uint32_t i;

    for (i = 0; i < file->channel_count; i++) {
        if (file->targets[i] == NULL) {
            continue;
        }
        if (file->types[i] == LK_TYPE_BOOL) {
            sim_in_set_bool(file->targets[i], values[i] != 0);
        } else {
            memcpy(&value, &values[i], sizeof(value));
            sim_in_set_float(file->targets[i], value);
        }
    }
}

void sim_file_in_advance_all(
    sim_file_in_t *files,
    uint64_t time_us)
{
    sim_file_in_t *file;

    for (file = files; file != NULL; file = file->next) {
        while (file->tag == SIM_FILE_IN_SAMPLE && file->u.sample.time_us <= time_us) {
            sim_file_in_apply(file);
            sim_file_in_read_sample(file);
        }
    }
}
