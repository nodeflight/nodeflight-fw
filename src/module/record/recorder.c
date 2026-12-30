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
 * free between the calls of FatFs, and that of core/disk_file.h, which protects the file from the other writers,
 * between the calls that open, close and remove it.
 */

#include "module/record/recorder_md.h"

#include "core/capture.h"
#include "core/config.h"
#include "core/disk_access.h"
#include "core/disk_file.h"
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

#include "ff.h"
#include "tinyprintf.h"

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
#define RECORDER_CHUNK (32 * FF_MAX_SS)

/* Longest time that a loss of power takes from the file, beside the time of a write */
#define RECORDER_SYNC_MS 1000

#define RECORDER_DIR        "rec"
#define RECORDER_SUFFIX     ".nfrec"
#define RECORDER_DIGITS     5
#define RECORDER_NUMBER_MAX 99999

/* Bytes of "/<number>.nfrec" with the terminator */
#define RECORDER_NAME_SIZE (1 + RECORDER_DIGITS + sizeof(RECORDER_SUFFIX))

typedef struct recorder_s recorder_t;
typedef struct recorder_file_s recorder_file_t;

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
    sc_client_t client;
    recorder_t *next;
    const char *name;
    sc_t *sched;
    const disk_access_t *dacc;
    uint32_t decimation;
    /* NULL for `-`, always true */
    const bool *run;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(RECORDER) task_stack;
    capture_buffer_t capture;
    /* Of the channels that are set in the capture */
    const char **names;
    /* Holds a chunk, and the part of the file that crosses its end */
    uint8_t *chunk;
    /* The directory in dir_len bytes, and room for the name of a file */
    char *path;
    uint32_t dir_len;
    /*
     * The client of the schedule leaves IDLE and RECORDING, and FAILED; the task leaves STOPPING, and RECORDING after
     * an error. The client interrupts the task, never the other way round, so only the task needs a critical section
     */
    volatile recorder_state_t state;
    union {
        /* RECORDING, STOPPING */
        struct {
            capture_run_t run;
        } recording;
    } u;
};

/* The open file of a recording */
struct recorder_file_s {
    disk_file_t file;
    /* Bytes in the chunk, and those of them that are written */
    uint32_t len;
    uint32_t done;
    uint32_t samples;
    /* Time of the last sync */
    rtos_tick_t synced;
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
 * Returns the samples of channel_count values that the ring has room for
 */
static uint32_t recorder_ring_samples(
    const recorder_t *rec,
    uint8_t channel_count)
{
    return rec->capture.ring_words / capture_sample_words(channel_count);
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
        cf_error("Read-only disk %s", dacc->name);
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

/**
 * Creates the directory if it is missing; the path holds its name
 */
static FRESULT recorder_make_dir(
    const recorder_t *rec)
{
    FRESULT res = f_mkdir(rec->path);

    /* Another recorder can have created it */
    return (res == FR_EXIST) ? FR_OK : res;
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
    uint32_t path_size;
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
    rec->dir_len = (uint32_t) strlen(dacc->name) + sizeof("//" RECORDER_DIR) - 1;
    path_size = rec->dir_len + RECORDER_NAME_SIZE;
    if (capture_buffer_init(&rec->capture, channels, (uint32_t) args[RECORDER_ARG_BUFFER].const_int) < 0 ||
        rtos_alloc_stage((void **) &rec->names, channels * sizeof(char *)) < 0 ||
        rtos_alloc_stage((void **) &rec->chunk, RECORDER_CHUNK + part_size) < 0 ||
        rtos_alloc_stage((void **) &rec->path, path_size) < 0) {
        return -1;
    }
    tfp_snprintf(rec->path, path_size, "/%s/" RECORDER_DIR, dacc->name);

    /*
     * Here, since a card can take longer to create it than the ring lasts, which drops samples of the first recording.
     * An error does not end the load: the start of a recording tries again, and logs it
     */
    if (disk_access_hold(dacc)) {
        recorder_make_dir(rec);
        disk_access_release(dacc);
    }

    if (RTOS_TASK_MODULE(RECORDER, name, &rec->task, &rec->task_stack, recorder_task, rec) < 0) {
        return -1;
    }
    sc_register_client(rec->sched, &rec->client, recorder_sch_init, recorder_sch_run, rec);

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
    uint32_t batch = RECORDER_CHUNK / nfrec_sample_size(count);
    uint32_t batch_max = recorder_ring_samples(rec, count) / 2;

    /* A chunk per wake of the task, and time to write it before the ring is full. A chunk holds a sample or more */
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
        });
    rec->state = RECORDER_RECORDING;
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
            rec->state = RECORDER_STOPPING;
            rtos_task_notify(rec->task, RTOS_NOTIFY_EVENT, 1);
        }
        break;
    case RECORDER_FAILED:
        if (!run) {
            rec->state = RECORDER_IDLE;
        }
        break;
    case RECORDER_LOADING:
    case RECORDER_EMPTY:
    case RECORDER_STOPPING:
        break;
    }
}

/*
 * Functions below run in the task of the recorder. A FatFs result reports an error of a recording: FR_DENIED a full
 * disk, also from disk_file_open(), FR_EXIST that every number is in use, and FR_LOCKED a disk that the USB host owns.
 */

/**
 * Writes the chunk up to end; a full disk leaves a part of it in the file
 */
static FRESULT recorder_write(
    recorder_t *rec,
    recorder_file_t *file,
    uint32_t end)
{
    UINT len = end - file->done;
    UINT written;
    FRESULT res = f_write(&file->file.fil, &rec->chunk[file->done], len, &written);

    file->done = end;
    return (res == FR_OK && written != len) ? FR_DENIED : res;
}

static FRESULT recorder_sync(
    recorder_file_t *file)
{
    file->synced = rtos_tick_count();
    return f_sync(&file->file.fil);
}

/**
 * Returns the ticks until the next sync, 0 if it is due
 */
static rtos_tick_t recorder_sync_left(
    const recorder_file_t *file)
{
    rtos_tick_t elapsed = rtos_tick_count() - file->synced;
    rtos_tick_t interval = rtos_ms_to_ticks(RECORDER_SYNC_MS);

    return (elapsed < interval) ? interval - elapsed : 0;
}

/**
 * Adds the size bytes behind the chunk to it, and writes it once full
 */
static FRESULT recorder_put(
    recorder_t *rec,
    recorder_file_t *file,
    uint32_t size)
{
    FRESULT res;

    file->len += size;
    if (file->len < RECORDER_CHUNK) {
        return FR_OK;
    }
    res = recorder_write(rec, file, RECORDER_CHUNK);
    file->len -= RECORDER_CHUNK;
    file->done = 0;
    memcpy(rec->chunk, &rec->chunk[RECORDER_CHUNK], file->len);
    /* Here too: a ring that fills as fast as the disk writes never empties */
    if (res == FR_OK && recorder_sync_left(file) == 0) {
        res = recorder_sync(file);
    }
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
 * Returns the number of a file name of a record, or 0 for another name; FatFs compares names without case
 */
static uint32_t recorder_parse_name(
    const char *name)
{
    const char *suffix = RECORDER_SUFFIX;
    uint32_t number = 0;
    uint8_t i;

    for (i = 0; i < RECORDER_DIGITS; i++, name++) {
        if (*name < '0' || *name > '9') {
            return 0;
        }
        number = number * 10 + (uint32_t) (*name - '0');
    }
    for (; *suffix != '\0'; suffix++, name++) {
        if (*name != *suffix && (*suffix == '.' || *name != *suffix - 'a' + 'A')) {
            return 0;
        }
    }
    return (*name == '\0') ? number : 0;
}

/**
 * Finds the number after the highest in the directory, from 1, and creates a missing directory
 */
static __attribute__((noinline)) FRESULT recorder_next_number(
    recorder_t *rec,
    uint32_t *next)
{
    uint32_t number;
    FILINFO fno;
    FRESULT res;
    DIR dir;

    *next = 1;
    rec->path[rec->dir_len] = '\0';
    res = f_opendir(&dir, rec->path);
    if (res == FR_NO_PATH) {
        /* Removed since the load, or the disk was not ready then */
        return recorder_make_dir(rec);
    }
    while (res == FR_OK) {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == '\0') {
            break;
        }
        number = recorder_parse_name(fno.fname);
        if (number >= *next) {
            *next = number + 1;
        }
    }
    f_closedir(&dir);
    return res;
}

/**
 * Creates the file with the first free number from number on, and sets the path
 */
static FRESULT recorder_create(
    recorder_t *rec,
    uint32_t number,
    disk_file_t *file)
{
    FRESULT res;

    /* Another recorder on the disk can take the number after the search */
    for (; number <= RECORDER_NUMBER_MAX; number++) {
        tfp_snprintf(&rec->path[rec->dir_len], RECORDER_NAME_SIZE, "/%05lu" RECORDER_SUFFIX, (unsigned long) number);
        res = disk_file_open(file, rec->path, FA_WRITE | FA_CREATE_NEW);
        if (res != FR_EXIST) {
            return res;
        }
    }
    return FR_EXIST;
}

/**
 * Writes the channels and the samples up to the end of the recording
 */
static FRESULT recorder_write_samples(
    recorder_t *rec,
    recorder_file_t *file)
{
    capture_run_t *run = &rec->u.recording.run;
    const uint8_t count = run->config.channel_count;
    const uint32_t sample_size = nfrec_sample_size(count);
    const capture_sample_t *sample;
    FRESULT res = FR_OK;
    bool stopping;
    uint8_t i;

    for (i = 0; i < count && res == FR_OK; i++) {
        res = recorder_put(rec, file, recorder_encode_channel(rec, &rec->chunk[file->len], i));
    }
    while (res == FR_OK) {
        /* Read before the ring, which gets no sample after the change */
        stopping = rec->state == RECORDER_STOPPING;
        while (res == FR_OK && (sample = capture_peek(run)) != NULL) {
            nfrec_encode_sample(&rec->chunk[file->len], sample, count);
            capture_release(run);
            file->samples++;
            res = recorder_put(rec, file, sample_size);
        }
        if (res == FR_OK && (stopping || recorder_sync_left(file) == 0) && file->len > file->done) {
            res = recorder_write(rec, file, file->len);
        }
        if (stopping) {
            break;
        }
        if (res == FR_OK && recorder_sync_left(file) == 0) {
            res = recorder_sync(file);
        }
        if (res == FR_OK) {
            rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, recorder_sync_left(file));
        }
    }
    return res;
}

/**
 * Writes one file, from its creation to its close; the chunk holds the head_size bytes of the head
 *
 * Not inlined: the open file would stay on the stack during the search of the number.
 */
static __attribute__((noinline)) FRESULT recorder_write_file(
    recorder_t *rec,
    uint32_t number,
    uint32_t head_size,
    uint32_t *samples)
{
    recorder_file_t file;
    FRESULT close_res;
    FRESULT res = recorder_create(rec, number, &file.file);
    bool empty;

    if (res != FR_OK) {
        return res;
    }
    file.len = head_size;
    file.done = 0;
    file.samples = 0;
    file.synced = rtos_tick_count();
    res = recorder_write_samples(rec, &file);
    empty = f_size(&file.file.fil) == 0;
    close_res = disk_file_close(&file.file);
    if (empty) {
        /* A full disk would collect a file without a header at each start */
        disk_file_remove(rec->path, &file.file.fil);
    }
    *samples = file.samples;
    return (res == FR_OK) ? close_res : res;
}

/**
 * Records one file, and holds the disk meanwhile
 */
static FRESULT recorder_record(
    recorder_t *rec,
    uint32_t *samples)
{
    /* First, so that the parameter digest is that of the start */
    uint32_t head_size = recorder_encode_head(rec);
    uint32_t number;
    FRESULT res;

    if (!disk_access_hold(rec->dacc)) {
        return FR_LOCKED;
    }
    res = recorder_next_number(rec, &number);
    if (res == FR_OK) {
        res = recorder_write_file(rec, number, head_size, samples);
    }
    disk_access_release(rec->dacc);
    return res;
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
    FRESULT res)
{
    switch (res) {
    case FR_LOCKED:
        log_println("[recorder error]: Disk exported %s", rec->dacc->name);
        break;
    case FR_EXIST:
        log_println("[recorder error]: No number left %s", rec->path);
        break;
    case FR_DENIED:
        log_println("[recorder error]: Disk full %s", rec->path);
        break;
    default:
        log_println("[recorder error]: Cannot write %s, FR %d", rec->path, (int) res);
        break;
    }
}

void recorder_task(
    void *storage)
{
    recorder_t *rec = storage;
    uint32_t samples = 0;
    uint32_t due;
    FRESULT res;

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, RTOS_WAIT_FOREVER);
        /* A notification of the last recording can wait too */
        if (rec->state != RECORDER_RECORDING && rec->state != RECORDER_STOPPING) {
            continue;
        }
        res = recorder_record(rec, &samples);
        due = recorder_finish(rec);
        if (res == FR_OK) {
            log_println(
                "recorded %s: %lu samples, %lu dropped",
                rec->path,
                (unsigned long) samples,
                (unsigned long) (due - samples));
        } else {
            recorder_log_error(rec, res);
        }
    }
}
