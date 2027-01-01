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
 * The module `recorder`, with the lines of its channels: records samples of a schedule in files (lib/nfrec.h).
 *
 * A client of the schedule reads the `run` link and starts and stops the capture, so the first sample is that of the
 * run that sees the change. The task of the recorder writes the file: it opens it after the start, while the ring takes
 * the samples.
 *
 * The task meets the conditions of sc_remove_tap(). It has no mutex of its own; the lock that FatFs has on a volume is
 * free between the calls of FatFs, and that of core/file.h, which protects the file from the other writers,
 * between the calls that open, close and remove it.
 */

#include "management/record/recorder_md.h"

#include "core/capture.h"
#include "core/config.h"
#include "core/disk_access.h"
#include "core/disk_numbered.h"
#include "core/fault_monitor.h"
#include "core/file.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/log.h"
#include "core/module.h"
#include "lib/nfrec.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/str_dup.h"
#include "integration/rtos.h"
#include "lib/strops.h"


#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Least samples of the ring, as for the module `monitor` */
#define RECORDER_SAMPLES_MIN 32

/*
 * Bytes of a write, at a multiple of its size in the file: whole sectors, which FatFs passes on as one transfer per
 * cluster. A card can block for longer than the ring lasts, and does so more often with small writes: one that lost
 * a third of the samples at 192 kB/s with 2 KiB lost about 5 % with 16 KiB, and as many with 32 KiB
 */
#define RECORDER_CHUNK (32 * DISK_ACCESS_SECTOR_SIZE)

/*
 * Samples that wait in the ring before the task moves them to the chunk: at most these bytes, and this part of the ring.
 * They take room from the samples that the ring holds during the next write
 */
#define RECORDER_BATCH_BYTES     2048
#define RECORDER_BATCH_RING_PART 8

/* Longest time that a loss of power takes from the file, beside the time of a write */
#define RECORDER_SYNC_MS 1000

#define RECORDER_DIR    "rec"
#define RECORDER_SUFFIX ".nfrec"

typedef struct recorder_s recorder_t;
typedef struct recorder_part_s recorder_part_t;

typedef enum recorder_state_s {
    /* The stage of the recorder has not started: takes channels */
    RECORDER_LOADING = 0,
    /* Started without channels: never records */
    RECORDER_EMPTY,
    /* `run` has been false since the last recording */
    RECORDER_IDLE,
    /* The schedule fills the ring, the task writes the file */
    RECORDER_RECORDING,
    /* `run` has ended the recording: the task writes the rest of the ring */
    RECORDER_STOPPING,
    /* An error has ended the recording, and `run` has been true since */
    RECORDER_FAILED
} recorder_state_t;

struct recorder_s {
    recorder_t *next;
    const char *name;
    sc_t *sched;
    const disk_access_t *dacc;
    uint32_t decimation;
    /* NULL for `-`, always true */
    const bool *run;
    fault_monitor_t *fault_lost;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(RECORDER) task_stack;
    capture_buffer_t capture;
    /* Of the channels that are set in the capture */
    const char **names;
    /* Holds a chunk, and the part of the file that crosses its end */
    uint8_t *chunk;
    disk_numbered_t files;
    file_t *file;
    /*
     * The client of the schedule leaves IDLE and RECORDING, and FAILED; the task leaves STOPPING, and RECORDING after
     * an error. The client interrupts the task, never the other way round, so only the task needs a critical section
     */
    volatile recorder_state_t state;
    union {
        /* RECORDING, STOPPING */
        struct {
            capture_run_t run;
            /* STOPPING, of the client: runs up to the next sample that the next recording misses, 1 while `run` is false */
            uint32_t missed_left;
        } recording;
    } u;
};

/* How far a recording has come: the part of the file in the chunk */
struct recorder_part_s {
    /* Bytes in the chunk, and those of them that are written */
    uint32_t len;
    uint32_t done;
    uint32_t samples;
    /* Time of the last sync */
    rtos_tick_t synced;
    /* Longest time in the file system, for the creation of the file or a write with the sync behind it: the ring is not
     * read meanwhile */
    rtos_tick_t write_max;
    /* Most samples that waited in the ring */
    uint32_t waiting_max;
};

/* Only the loader reads and changes the list */
static recorder_t *recorders;

static void recorder_sch_init(
    float period_sec,
    void *storage);

static void recorder_sch_run(void *storage);

static void recorder_task(void *storage);

static recorder_t *recorder_get(
    const char *name)
{
    recorder_t *rec = recorders;

    while (rec != NULL && strops_cmp(rec->name, name) != 0) {
        rec = rec->next;
    }
    return rec;
}

/**
 * Checks the arguments of a `recorder` line
 */
static bool recorder_check_args(
    const char *name,
    const md_arg_t *args,
    const disk_access_t *dacc)
{
    int32_t channels = args[RECORDER_ARG_CHANNELS].const_int;
    int32_t bytes = args[RECORDER_ARG_BUFFER].const_int;
    int32_t bytes_min;

    if (name == NULL) {
        cf_error("No recorder name");
        return false;
    }
    if (recorder_get(name) != NULL) {
        cf_error("Dup recorder %s", name);
        return false;
    }
    if (strlen(sc_get_name(args[RECORDER_ARG_SCHEDULE].sched)) > NFREC_NAME_MAX) {
        cf_error("Sch name >%dB", NFREC_NAME_MAX);
        return false;
    }
    if (dacc == NULL) {
        cf_error("Unknown disk %s", args[RECORDER_ARG_DISK].name);
        return false;
    }
    if (disk_access_is_read_only(dacc)) {
        cf_error("Read-only disk %s", disk_access_get_name(dacc));
        return false;
    }
    if (channels < 1 || channels > UINT8_MAX) {
        cf_error("Channels %ld, 1<=x<=%d", (long) channels, UINT8_MAX);
        return false;
    }
    bytes_min = (int32_t) (RECORDER_SAMPLES_MIN * nfrec_sample_size((uint8_t) channels));
    if (bytes < bytes_min) {
        cf_error("Buffer %ld, min %ld", (long) bytes, (long) bytes_min);
        return false;
    }
    if (args[RECORDER_ARG_DECIMATION].const_int < 1) {
        cf_error("Decimation %ld, min 1", (long) args[RECORDER_ARG_DECIMATION].const_int);
        return false;
    }
    return true;
}

MD_STORAGE(recorder, recorder_t);

int recorder_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    const disk_access_t *dacc = disk_access_get(args[RECORDER_ARG_DISK].name);
    uint32_t part_size;
    uint8_t channels;
    recorder_t *rec = storage;

    if (!recorder_check_args(name, args, dacc)) {
        return -1;
    }
    channels = (uint8_t) args[RECORDER_ARG_CHANNELS].const_int;

    rec->name = name;
    rec->sched = args[RECORDER_ARG_SCHEDULE].sched;
    rec->dacc = dacc;
    rec->decimation = (uint32_t) args[RECORDER_ARG_DECIMATION].const_int;
    if (args[RECORDER_ARG_RUN].name != NULL &&
        lk_request(args[RECORDER_ARG_RUN].name, LK_TYPE_BOOL, (const void **) &rec->run) < 0) {
        return -1;
    }

    part_size = nfrec_sample_size(channels);
    if (part_size < NFREC_CHANNEL_SIZE_MAX) {
        part_size = NFREC_CHANNEL_SIZE_MAX;
    }
    if (capture_buffer_init(&rec->capture, channels, (uint32_t) args[RECORDER_ARG_BUFFER].const_int) < 0 ||
        rtos_alloc((void **) &rec->names, channels * sizeof(char *)) < 0 ||
        rtos_alloc((void **) &rec->chunk, RECORDER_CHUNK + part_size) < 0 ||
        disk_numbered_init(&rec->files, disk_access_get_name(dacc), RECORDER_DIR, RECORDER_SUFFIX) < 0) {
        return -1;
    }
    rec->file = file_alloc();
    if (rec->file == NULL) {
        return -1;
    }
    rec->fault_lost = fault_monitor_register("recorder.lost", name);
    if (rec->fault_lost == NULL) {
        return -1;
    }

    /*
     * Here, since a card can take longer to create it than the ring lasts, which drops samples of the first recording.
     * An error does not end the load: the start of a recording tries again, and logs it
     */
    disk_numbered_make_dir(&rec->files);

    if (RTOS_TASK_MODULE(RECORDER, name, &rec->task, &rec->task_stack, recorder_task, rec) < 0) {
        return -1;
    }
    if (sc_register_observer(rec->sched, recorder_sch_init, recorder_sch_run, rec) < 0) {
        return -1;
    }

    rec->next = recorders;
    recorders = rec;
    return 0;
}

static int recorder_add_channel(
    const char *recorder,
    lk_type_t type,
    const char *link)
{
    recorder_t *rec = recorder_get(recorder);
    uint8_t count;
    uint8_t i;

    if (rec == NULL) {
        cf_error("Unknown recorder %s", recorder);
        return -1;
    }
    /* A running recorder never gets a channel, whose link the end of a later stage could leave unresolved */
    if (rec->state != RECORDER_LOADING) {
        cf_error("Recorder %s started", recorder);
        return -1;
    }
    if (!nfrec_name_fits(link)) {
        cf_error("Channel name >%dB", NFREC_NAME_MAX);
        return -1;
    }
    count = capture_get_channel_count(&rec->capture);
    if (count == rec->capture.channel_max) {
        cf_error("Channels >%d", rec->capture.channel_max);
        return -1;
    }
    for (i = 0; i < count; i++) {
        if (strops_cmp(rec->names[i], link) == 0) {
            cf_error("Dup channel %s", link);
            return -1;
        }
    }
    if (str_dup(&rec->names[count], link) < 0) {
        return -1;
    }
    return capture_request_channel(&rec->capture, count, type, link);
}

MD_NO_STORAGE(recorder_rec_f);

int recorder_rec_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return recorder_add_channel(
        args[RECORDER_REC_F_ARG_RECORDER].name, LK_TYPE_FLOAT, args[RECORDER_REC_F_ARG_VALUE].name);
}

MD_NO_STORAGE(recorder_rec_b);

int recorder_rec_b_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return recorder_add_channel(
        args[RECORDER_REC_B_ARG_RECORDER].name, LK_TYPE_BOOL, args[RECORDER_REC_B_ARG_VALUE].name);
}

MD_NO_STORAGE(recorder_rec_i);

int recorder_rec_i_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return recorder_add_channel(
        args[RECORDER_REC_I_ARG_RECORDER].name, LK_TYPE_INT, args[RECORDER_REC_I_ARG_VALUE].name);
}

/* At the start of the stage: its links are resolved */
void recorder_sch_init(
    float period_sec,
    void *storage)
{
    recorder_t *rec = storage;

    if (capture_get_channel_count(&rec->capture) == 0) {
        log_println("[recorder error]: No channels %s", rec->name);
        rec->state = RECORDER_EMPTY;
    } else {
        rec->state = RECORDER_IDLE;
    }
}

/**
 * Starts the capture, in the schedule; the run in progress gives the first sample
 */
static void recorder_start(
    recorder_t *rec)
{
    uint8_t count = capture_get_channel_count(&rec->capture);
    uint32_t batch = RECORDER_BATCH_BYTES / nfrec_sample_size(count);
    uint32_t batch_max = capture_get_capacity(&rec->capture) / RECORDER_BATCH_RING_PART;

    /* One sample or more: the largest sample has 1028 bytes, and the ring has room for RECORDER_SAMPLES_MIN */
    if (batch > batch_max) {
        batch = batch_max;
    }
    capture_start(
        &rec->u.recording.run,
        &rec->capture,
        &(const capture_config_t) {
            .sched = rec->sched,
            .decimation = rec->decimation,
            .channel_count = count,
            .batch = (uint16_t) batch,
            .reader = rec->task,
            .fault_lost = rec->fault_lost,
        });
    rec->state = RECORDER_RECORDING;
}

/**
 * Counts a sample that the next recording would have if it had started at once
 */
static void recorder_miss(
    recorder_t *rec)
{
    if (--rec->u.recording.missed_left == 0) {
        rec->u.recording.missed_left = rec->decimation;
        fault_monitor_report(rec->fault_lost);
    }
}

void recorder_sch_run(
    void *storage)
{
    recorder_t *rec = storage;
    bool run = rec->run == NULL || *rec->run;

    switch (rec->state) {
    case RECORDER_IDLE:
        /* The header needs the final config digest */
        if (run && identity_get_load_state() != IDENTITY_LOAD_RUNNING) {
            recorder_start(rec);
            rtos_task_notify(rec->task, RTOS_NOTIFY_EVENT, 1);
        }
        break;
    case RECORDER_RECORDING:
        if (!run) {
            capture_stop(&rec->u.recording.run);
            rec->u.recording.missed_left = 1;
            rec->state = RECORDER_STOPPING;
            rtos_task_notify(rec->task, RTOS_NOTIFY_EVENT, 1);
        }
        break;
    case RECORDER_FAILED:
        if (!run) {
            rec->state = RECORDER_IDLE;
        }
        break;
    case RECORDER_STOPPING:
        if (run) {
            recorder_miss(rec);
        } else {
            rec->u.recording.missed_left = 1;
        }
        break;
    case RECORDER_LOADING:
    case RECORDER_EMPTY:
        break;
    }
}

/* Functions below run in the task of the recorder */

/**
 * Returns the ticks until the next sync, 0 if it is due
 */
static rtos_tick_t recorder_sync_left(
    const recorder_part_t *part)
{
    rtos_tick_t elapsed = rtos_tick_count() - part->synced;
    rtos_tick_t interval = rtos_ms_to_ticks(RECORDER_SYNC_MS);

    return (elapsed < interval) ? interval - elapsed : 0;
}

/**
 * Writes the chunk up to end, and syncs the file if it is due; a full disk leaves a part of the chunk in the file
 */
static file_status_t recorder_write(
    recorder_t *rec,
    recorder_part_t *part,
    uint32_t end)
{
    rtos_tick_t start = rtos_tick_count();
    rtos_tick_t elapsed;
    file_status_t res = FILE_OK;

    if (end > part->done) {
        res = file_write(rec->file, &rec->chunk[part->done], end - part->done);
        part->done = end;
    }
    if (res == FILE_OK && recorder_sync_left(part) == 0) {
        part->synced = rtos_tick_count();
        res = file_sync(rec->file);
    }
    elapsed = rtos_tick_count() - start;
    if (elapsed > part->write_max) {
        part->write_max = elapsed;
    }
    return res;
}

/**
 * Adds the size bytes behind the chunk to it, and writes it once full
 */
static file_status_t recorder_put(
    recorder_t *rec,
    recorder_part_t *part,
    uint32_t size)
{
    file_status_t res;

    part->len += size;
    if (part->len < RECORDER_CHUNK) {
        return FILE_OK;
    }
    res = recorder_write(rec, part, RECORDER_CHUNK);
    part->len -= RECORDER_CHUNK;
    part->done = 0;
    memcpy(rec->chunk, &rec->chunk[RECORDER_CHUNK], part->len);
    return res;
}

/**
 * Writes the head to the empty chunk
 *
 * Not inlined, as the functions below: their buffers would stay on the stack during the writes.
 */
static __attribute__((noinline)) uint32_t recorder_encode_head(
    recorder_t *rec)
{
    uint8_t count = capture_get_channel_count(&rec->capture);
    nfrec_head_t head = {
        .period_sec = sc_get_period(rec->sched),
        .decimation = rec->decimation,
        .channel_count = count,
    };
    const uint8_t *build_id = NULL;
    uint8_t len = identity_get_build_id(&build_id);
    uint32_t channels_size = 0;
    uint8_t i;

    head.build_id_len = (len < NFREC_BUILD_ID_MAX) ? len : NFREC_BUILD_ID_MAX;
    if (len > 0) {
        memcpy(head.build_id, build_id, head.build_id_len);
    }
    memcpy(head.config_digest, identity_get_config_digest(), SHA256_SIZE);
    param_get_digest(head.param_digest);
    strcpy(head.schedule, sc_get_name(rec->sched));
    for (i = 0; i < count; i++) {
        channels_size += nfrec_channel_size(rec->names[i]);
    }
    return nfrec_encode_head(rec->chunk, &head, channels_size);
}

static __attribute__((noinline)) uint32_t recorder_encode_channel(
    const recorder_t *rec,
    uint8_t *dst,
    uint8_t index)
{
    nfrec_channel_t channel = {.type = rec->capture.channels[index].type};

    strcpy(channel.name, rec->names[index]);
    return nfrec_encode_channel(dst, &channel);
}

/**
 * Writes the channels and the samples up to the end of the recording
 */
static file_status_t recorder_write_samples(
    recorder_t *rec,
    recorder_part_t *part)
{
    capture_run_t *run = &rec->u.recording.run;
    const uint8_t count = run->config.channel_count;
    const uint32_t sample_size = nfrec_sample_size(count);
    const capture_sample_t *sample;
    file_status_t res = FILE_OK;
    uint32_t waiting;
    bool stopping;
    uint8_t i;

    for (i = 0; i < count && res == FILE_OK; i++) {
        res = recorder_put(rec, part, recorder_encode_channel(rec, &rec->chunk[part->len], i));
    }
    while (res == FILE_OK) {
        /* Read before the ring, which gets no sample after the change */
        stopping = rec->state == RECORDER_STOPPING;
        while (res == FILE_OK && (sample = capture_peek(run)) != NULL) {
            /* Only this task reads the ring, so it is fullest before a sample leaves it */
            waiting = capture_get_waiting(run);
            if (waiting > part->waiting_max) {
                part->waiting_max = waiting;
            }
            nfrec_encode_sample(&rec->chunk[part->len], sample, count);
            capture_release(run);
            part->samples++;
            res = recorder_put(rec, part, sample_size);
        }
        if (res == FILE_OK && (stopping || recorder_sync_left(part) == 0)) {
            res = recorder_write(rec, part, part->len);
        }
        if (stopping) {
            break;
        }
        if (res == FILE_OK) {
            rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, recorder_sync_left(part));
        }
    }
    return res;
}

/**
 * Records one file; part has the head of it
 */
static file_status_t recorder_record(
    recorder_t *rec,
    recorder_part_t *part)
{
    file_status_t close_res;
    rtos_tick_t start = rtos_tick_count();
    file_status_t res = disk_numbered_create(&rec->files, rec->file);
    bool empty;

    if (res != FILE_OK) {
        return res;
    }
    part->synced = rtos_tick_count();
    part->write_max = part->synced - start;
    res = recorder_write_samples(rec, part);
    empty = file_get_size(rec->file) == 0;
    close_res = file_close(rec->file);
    if (empty) {
        /* A full disk would collect a file without a header at each start */
        file_remove(disk_numbered_get_path(&rec->files));
    }
    return (res == FILE_OK) ? close_res : res;
}

/**
 * Ends the recording, one that still runs as failed; returns the number of samples that were due
 */
static uint32_t recorder_finish(
    recorder_t *rec)
{
    uint32_t due;

    rtos_critical_enter();
    due = capture_get_number(&rec->u.recording.run);
    if (rec->state == RECORDER_RECORDING) {
        capture_stop(&rec->u.recording.run);
        rec->state = RECORDER_FAILED;
    } else {
        rec->state = RECORDER_IDLE;
    }
    rtos_critical_exit();
    return due;
}

static void recorder_log_error(
    const recorder_t *rec,
    file_status_t res)
{
    switch (res) {
    case FILE_EXPORTED:
        log_println("[recorder error]: Disk exported %s", disk_access_get_name(rec->dacc));
        break;
    case FILE_EXISTS:
        log_println("[recorder error]: No number left %s", disk_numbered_get_path(&rec->files));
        break;
    case FILE_FULL:
        log_println("[recorder error]: Disk full %s", disk_numbered_get_path(&rec->files));
        break;
    default:
        log_println("[recorder error]: Cannot write %s, error %d", disk_numbered_get_path(&rec->files), (int) res);
        break;
    }
}

/**
 * Logs a finished file, with how close the disk came to a loss of samples
 */
static void recorder_log_done(
    const recorder_t *rec,
    const recorder_part_t *part,
    uint32_t due)
{
    log_println(
        "recorded %s: %lu samples, %lu dropped",
        disk_numbered_get_path(&rec->files),
        (unsigned long) part->samples,
        (unsigned long) (due - part->samples));
    /* A line of its own: both together can exceed LOG_MAX_LEN */
    log_println(
        "recorder %s: buffer %lu %%, write %lu ms",
        rec->name,
        (unsigned long) (part->waiting_max * 100 / capture_get_capacity(&rec->capture)),
        (unsigned long) rtos_ticks_to_ms(part->write_max));
}

void recorder_task(
    void *storage)
{
    recorder_t *rec = storage;
    recorder_part_t part;
    uint32_t due;
    file_status_t res;

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, RTOS_WAIT_FOREVER);
        /* A notification of the last recording can wait too */
        if (rec->state != RECORDER_RECORDING && rec->state != RECORDER_STOPPING) {
            continue;
        }
        /* First, so that the parameter digest is that of the start */
        part = (recorder_part_t) {.len = recorder_encode_head(rec)};
        res = recorder_record(rec, &part);
        due = recorder_finish(rec);
        if (res == FILE_OK) {
            recorder_log_done(rec, &part, due);
        } else {
            recorder_log_error(rec, res);
        }
    }
}
