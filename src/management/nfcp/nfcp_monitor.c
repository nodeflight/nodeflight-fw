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

#include "management/nfcp/nfcp_monitor.h"
#include "management/nfcp/nfcp_cls_monitor.h"
#include "management/nfcp/nfcp_cls_monitor_pkt.h"
#include "management/nfcp/nfcp_monitor_md.h"

#include "core/capture.h"
#include "core/config.h"
#include "core/module.h"
#include "integration/rtos.h"

#include <stdbool.h>
#include <stddef.h>

/* Bytes of a frame before its samples */
#define NFCP_MONITOR_FRAME_HEAD (NFCP_PKT_HDR_INFO_LEN + NFCP_CLS_MONITOR_PKT_FRAME_LEN)

/* Bytes of a sample of _channels values in a frame: the time and the values */
#define NFCP_MONITOR_FRAME_SAMPLE(_channels) (4 + 4 * (_channels))

/* Samples of _channels values in a full frame */
#define NFCP_MONITOR_FRAME_SAMPLES(_channels) \
    ((NFCP_MAX_PACKET_LENGTH - NFCP_MONITOR_FRAME_HEAD) / NFCP_MONITOR_FRAME_SAMPLE(_channels))

#define NFCP_MONITOR_CHANNELS_MAX 29

/* Least samples of the ring: two full frames with any number of channels, so one fills while the other is sent */
#define NFCP_MONITOR_SAMPLES_MIN 32

/* Longest wait of a sample for a frame to fill */
#define NFCP_MONITOR_PARTIAL_MS 50

_Static_assert(
    NFCP_MONITOR_FRAME_SAMPLES(NFCP_MONITOR_CHANNELS_MAX) == 1,
    "Sample of all channels does not fit a frame");
_Static_assert(
    NFCP_MONITOR_SAMPLES_MIN >= 2 * NFCP_MONITOR_FRAME_SAMPLES(1),
    "Smallest ring holds less than two frames");

struct nfcp_monitor_s {
    nfcp_monitor_t *next;
    const char *name;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(MONITOR) task_stack;
    /* Position of the `mod` line among those of monitors */
    uint8_t index;
    /*
     * Guards the state and u, and the reader side of the run: held for a frame from its first sample to the end of its
     * transmission. The sender takes the transmission inside it, so no task takes it with the transmission taken.
     */
    rtos_mutex_t mutex;
    /* The channels are those of the link that has the monitor; without meaning in the state FREE */
    capture_buffer_t buffer;
    nfcp_monitor_state_t state;
    union {
        struct {
            nfcp_t *nfcp;
            sc_t *sched;
            uint16_t decimation;
        } open;
        struct {
            nfcp_t *nfcp;
            capture_run_t run;
        } running;
    } u;
};

/* What the sender did with the waiting samples */
typedef enum nfcp_monitor_sent_s {
    NFCP_MONITOR_SENT_FRAME,
    /* The monitor streams, and too few samples wait */
    NFCP_MONITOR_SENT_NONE,
    /* The monitor does not stream */
    NFCP_MONITOR_SENT_STOPPED
} nfcp_monitor_sent_t;

/* The monitors in the order of their `mod` lines; only the loader adds one */
static nfcp_monitor_t *nfcp_monitors;

static void nfcp_monitor_task(void *storage);

MD_STORAGE(nfcp_monitor_monitor, nfcp_monitor_t);

int nfcp_monitor_monitor_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    int32_t channels = args[NFCP_MONITOR_MONITOR_ARG_CHANNELS].const_int;
    int32_t bytes = args[NFCP_MONITOR_MONITOR_ARG_BUFFER].const_int;
    nfcp_monitor_t **link = &nfcp_monitors;
    nfcp_monitor_t *monitor = storage;
    int32_t bytes_min;
    uint8_t index = 0;

    if (channels < 1 || channels > NFCP_MONITOR_CHANNELS_MAX) {
        cf_error("Channels %ld, 1<=x<=%d", (long) channels, NFCP_MONITOR_CHANNELS_MAX);
        return -1;
    }
    bytes_min = (int32_t) (NFCP_MONITOR_SAMPLES_MIN * capture_sample_words((uint8_t) channels) * sizeof(uint32_t));
    if (bytes < bytes_min) {
        cf_error("Buffer %ld, min %ld", (long) bytes, (long) bytes_min);
        return -1;
    }
    for (; *link != NULL; link = &(*link)->next) {
        index++;
    }
    if (index == UINT8_MAX) {
        cf_error("Monitors >%d", UINT8_MAX);
        return -1;
    }

    monitor->name = (name != NULL) ? name : "";
    monitor->index = index;
    if (rtos_mutex_init(&monitor->mutex) < 0) {
        return -1;
    }
    if (capture_buffer_init(&monitor->buffer, (uint8_t) channels, (uint32_t) bytes) < 0) {
        return -1;
    }
    if (RTOS_TASK_MODULE(MONITOR, name, &monitor->task, &monitor->task_stack, nfcp_monitor_task, monitor) < 0) {
        return -1;
    }

    /* The end of a session walks the list during the load too: the monitor is complete before it is linked in */
    rtos_compiler_barrier();
    *link = monitor;
    return 0;
}

uint8_t nfcp_monitor_get_count(
    void)
{
    const nfcp_monitor_t *monitor;
    uint8_t count = 0;

    for (monitor = nfcp_monitors; monitor != NULL; monitor = monitor->next) {
        count++;
    }
    return count;
}

nfcp_monitor_t *nfcp_monitor_get_by_index(
    uint8_t index)
{
    nfcp_monitor_t *monitor = nfcp_monitors;

    while (monitor != NULL && monitor->index != index) {
        monitor = monitor->next;
    }
    return monitor;
}

const char *nfcp_monitor_get_name(
    const nfcp_monitor_t *monitor)
{
    return monitor->name;
}

uint8_t nfcp_monitor_get_channels(
    const nfcp_monitor_t *monitor)
{
    return monitor->buffer.channel_max;
}

uint32_t nfcp_monitor_get_buffer_size(
    const nfcp_monitor_t *monitor)
{
    return monitor->buffer.ring_words * sizeof(uint32_t);
}

nfcp_monitor_state_t nfcp_monitor_get_state(
    const nfcp_monitor_t *monitor)
{
    return monitor->state;
}

static void nfcp_monitor_lock(
    nfcp_monitor_t *monitor)
{
    rtos_mutex_take(&monitor->mutex, RTOS_WAIT_FOREVER);
}

static void nfcp_monitor_unlock(
    nfcp_monitor_t *monitor)
{
    rtos_mutex_give(&monitor->mutex);
}

/**
 * Returns the link that has the monitor, or NULL for a free one; the monitor is locked
 */
static const nfcp_t *nfcp_monitor_get_link(
    const nfcp_monitor_t *monitor)
{
    switch (monitor->state) {
    case NFCP_MONITOR_OPEN:
        return monitor->u.open.nfcp;
    case NFCP_MONITOR_RUNNING:
        return monitor->u.running.nfcp;
    case NFCP_MONITOR_FREE:
        break;
    }
    return NULL;
}

/**
 * Returns OK if the link nfcp has the monitor, BUSY if another has it, NOT_OPEN for a free one; the monitor is locked
 */
static nfcp_status_t nfcp_monitor_check_link(
    const nfcp_monitor_t *monitor,
    const nfcp_t *nfcp)
{
    const nfcp_t *link = nfcp_monitor_get_link(monitor);

    if (link == NULL) {
        return NFCP_STATUS_NOT_OPEN;
    }
    return (link == nfcp) ? NFCP_STATUS_OK : NFCP_STATUS_BUSY;
}

/**
 * Ends the use of the monitor; the monitor is locked
 */
static void nfcp_monitor_free(
    nfcp_monitor_t *monitor)
{
    if (monitor->state == NFCP_MONITOR_RUNNING) {
        capture_stop(&monitor->u.running.run);
    }
    monitor->state = NFCP_MONITOR_FREE;
}

nfcp_status_t nfcp_monitor_open(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp,
    sc_t *sched,
    uint16_t decimation)
{
    nfcp_status_t status;

    nfcp_monitor_lock(monitor);
    if (nfcp_monitor_check_link(monitor, nfcp) == NFCP_STATUS_BUSY) {
        status = NFCP_STATUS_BUSY;
    } else if (decimation == 0) {
        status = NFCP_STATUS_RANGE;
    } else {
        nfcp_monitor_free(monitor);
        capture_buffer_clear(&monitor->buffer);
        monitor->u.open.nfcp = nfcp;
        monitor->u.open.sched = sched;
        monitor->u.open.decimation = decimation;
        monitor->state = NFCP_MONITOR_OPEN;
        status = NFCP_STATUS_OK;
    }
    nfcp_monitor_unlock(monitor);
    return status;
}

nfcp_status_t nfcp_monitor_set_channel(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp,
    uint8_t channel,
    lk_type_t type,
    const void *value)
{
    nfcp_status_t status;

    nfcp_monitor_lock(monitor);
    status = nfcp_monitor_check_link(monitor, nfcp);
    if (status == NFCP_STATUS_OK) {
        if (monitor->state == NFCP_MONITOR_RUNNING) {
            /* The schedule task reads the channels */
            status = NFCP_STATUS_BUSY;
        } else if (channel >= monitor->buffer.channel_max) {
            status = NFCP_STATUS_RANGE;
        } else if (!capture_has_type(type)) {
            status = NFCP_STATUS_TYPE;
        } else {
            capture_set_channel(&monitor->buffer, channel, type, value);
        }
    }
    nfcp_monitor_unlock(monitor);
    return status;
}

/**
 * nfcp_monitor_start() of a monitor in the state OPEN; the monitor is locked
 */
static nfcp_status_t nfcp_monitor_start_open(
    nfcp_monitor_t *monitor,
    uint8_t count)
{
    /* Copied before the state RUNNING takes the memory of the state OPEN */
    nfcp_t *nfcp = monitor->u.open.nfcp;
    const capture_config_t config = {
        .sched = monitor->u.open.sched,
        .decimation = monitor->u.open.decimation,
        .channel_count = count,
        .batch = (uint16_t) NFCP_MONITOR_FRAME_SAMPLES(count),
        .reader = monitor->task,
    };

    if (count == 0 || count > capture_get_channel_count(&monitor->buffer)) {
        return NFCP_STATUS_RANGE;
    }
    monitor->u.running.nfcp = nfcp;
    capture_start(&monitor->u.running.run, &monitor->buffer, &config);
    monitor->state = NFCP_MONITOR_RUNNING;
    /* Ends the wait without a timeout, so that a frame that does not fill is sent too */
    rtos_task_notify(monitor->task, RTOS_NOTIFY_EVENT, 1);
    return NFCP_STATUS_OK;
}

nfcp_status_t nfcp_monitor_start(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp,
    uint8_t count)
{
    nfcp_status_t status;

    nfcp_monitor_lock(monitor);
    status = nfcp_monitor_check_link(monitor, nfcp);
    if (status == NFCP_STATUS_OK) {
        if (monitor->state == NFCP_MONITOR_OPEN) {
            status = nfcp_monitor_start_open(monitor, count);
        } else if (count != monitor->u.running.run.config.channel_count) {
            status = NFCP_STATUS_BUSY;
        }
    }
    nfcp_monitor_unlock(monitor);
    return status;
}

nfcp_status_t nfcp_monitor_stop(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp)
{
    nfcp_status_t status;

    nfcp_monitor_lock(monitor);
    status = nfcp_monitor_check_link(monitor, nfcp);
    if (status == NFCP_STATUS_OK) {
        nfcp_monitor_free(monitor);
    }
    nfcp_monitor_unlock(monitor);
    return (status == NFCP_STATUS_NOT_OPEN) ? NFCP_STATUS_OK : status;
}

void nfcp_monitor_stop_all(
    nfcp_t *nfcp)
{
    nfcp_monitor_t *monitor;

    for (monitor = nfcp_monitors; monitor != NULL; monitor = monitor->next) {
        nfcp_monitor_stop(monitor, nfcp);
    }
}

static uint8_t *nfcp_monitor_put_u32(
    uint8_t *dst,
    uint32_t value)
{
    dst[0] = (uint8_t) (value >> 24);
    dst[1] = (uint8_t) (value >> 16);
    dst[2] = (uint8_t) (value >> 8);
    dst[3] = (uint8_t) value;
    return &dst[4];
}

/**
 * Writes the packet FRAME of the waiting samples, at least one, up to a full frame or the first gap in their numbers,
 * and removes them from the ring
 *
 * @return the length of the packet
 */
static int nfcp_monitor_build_frame(
    nfcp_monitor_t *monitor,
    uint8_t *buf)
{
    capture_run_t *run = &monitor->u.running.run;
    const uint8_t channel_count = run->config.channel_count;
    const capture_sample_t *sample = capture_peek(run);
    const uint32_t first = sample->number;
    uint8_t *samples = &buf[NFCP_MONITOR_FRAME_HEAD];
    uint8_t *dst = samples;
    uint32_t count = 0;
    uint8_t i;
    int len;

    do {
        dst = nfcp_monitor_put_u32(dst, sample->time_us);
        for (i = 0; i < channel_count; i++) {
            dst = nfcp_monitor_put_u32(dst, sample->values[i]);
        }
        capture_release(run);
        count++;
        sample = capture_peek(run);
    } while (sample != NULL && count < run->config.batch && sample->number == first + count);

    len = nfcp_set_header(buf, NFCP_CLS_MONITOR, NFCP_CLS_MONITOR_OP_FRAME, false, false, 0);
    return len + nfcp_cls_monitor_pkt_frame_pack(
                     &buf[len],
                     NFCP_MAX_PACKET_LENGTH - len,
                     &(const nfcp_cls_monitor_pkt_frame_t) {
                         .index = monitor->index,
                         .number = first,
                         .samples = samples,
                         .samples_len = (uint16_t) (dst - samples),
                     });
}

/**
 * Sends one frame, if a full one waits, or with partial set, if any sample waits
 *
 * The monitor stays locked during the transmission: a stop returns after it, so no frame follows the reply to STOP, or
 * the abort sequence at the end of the session.
 */
static nfcp_monitor_sent_t nfcp_monitor_send(
    nfcp_monitor_t *monitor,
    uint8_t *buf,
    bool partial)
{
    nfcp_monitor_sent_t sent;
    const capture_run_t *run;

    nfcp_monitor_lock(monitor);
    if (monitor->state != NFCP_MONITOR_RUNNING) {
        sent = NFCP_MONITOR_SENT_STOPPED;
    } else {
        run = &monitor->u.running.run;
        if (partial ? capture_peek(run) != NULL : capture_has_batch(run)) {
            nfcp_tx_packet(monitor->u.running.nfcp, buf, nfcp_monitor_build_frame(monitor, buf));
            sent = NFCP_MONITOR_SENT_FRAME;
        } else {
            sent = NFCP_MONITOR_SENT_NONE;
        }
    }
    nfcp_monitor_unlock(monitor);
    return sent;
}

static void nfcp_monitor_task(
    void *storage)
{
    nfcp_monitor_t *monitor = storage;
    uint8_t buf[NFCP_PACKET_BUFFER_SIZE];
    rtos_tick_t timeout = RTOS_WAIT_FOREVER;
    nfcp_monitor_sent_t sent;
    bool partial;

    for (;;) {
        /* A full frame waits, or the monitor has started; a timeout ends the wait for a frame to fill */
        partial = !rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, timeout);
        while ((sent = nfcp_monitor_send(monitor, buf, partial)) == NFCP_MONITOR_SENT_FRAME) {
            /*
             * A task that waits for the monitor or for the transmission becomes ready when it is given, but does not
             * own it. With a frame always waiting, this task would take both again, and a STOP never got through.
             */
            rtos_yield();
        }
        timeout = (sent == NFCP_MONITOR_SENT_STOPPED) ? RTOS_WAIT_FOREVER : rtos_ms_to_ticks(NFCP_MONITOR_PARTIAL_MS);
    }
}
