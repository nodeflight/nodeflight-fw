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
 * The module `monitor`: one instance is one buffer that streams the values of one schedule to an NFCP link. The class
 * MONITOR (nfcp_cls_monitor.c) finds the instances here, in the order of the `mod` lines, and drives them.
 *
 * A link uses a monitor from nfcp_monitor_open() to nfcp_monitor_stop(), or to the end of its session. The functions
 * that change a monitor run in the task of the link, wait for a frame in transmission, and are called without the
 * transmission taken (nfcp_tx_take()): the sender takes it while it holds the monitor.
 */

#pragma once

#include "core/link.h"
#include "core/scheduler.h"
#include "management/nfcp/nfcp.h"

#include <stdint.h>

typedef struct nfcp_monitor_s nfcp_monitor_t;

/* The state byte of LIST */
typedef enum nfcp_monitor_state_s {
    /* Used by no link */
    NFCP_MONITOR_FREE = 0,
    /* A link has set the schedule, and sets channels */
    NFCP_MONITOR_OPEN = 1,
    /* Streams to a link */
    NFCP_MONITOR_RUNNING = 2
} nfcp_monitor_state_t;

/**
 * Returns the number of monitors
 */
uint8_t nfcp_monitor_get_count(void);

/**
 * Returns the monitor at index, from 0 in the order of the `mod` lines, or NULL at or after the count
 */
nfcp_monitor_t *nfcp_monitor_get_by_index(uint8_t index);

/**
 * Returns the instance name, "" for an unnamed instance
 */
const char *nfcp_monitor_get_name(const nfcp_monitor_t *monitor);

/**
 * Returns the number of channels of the `mod` line
 */
uint8_t nfcp_monitor_get_channels(const nfcp_monitor_t *monitor);

/**
 * Returns the size of the ring, in bytes
 */
uint32_t nfcp_monitor_get_buffer_size(const nfcp_monitor_t *monitor);

/**
 * Returns the state; another link can change it at any time
 */
nfcp_monitor_state_t nfcp_monitor_get_state(const nfcp_monitor_t *monitor);

/**
 * Takes the monitor for the link nfcp, stopped and without channels; also if nfcp has it already
 *
 * @return OK; BUSY while another link has it; RANGE for a decimation of 0
 */
nfcp_status_t nfcp_monitor_open(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp,
    sc_t *sched,
    uint16_t decimation);

/**
 * Sets the source of a channel, as from lk_find()
 *
 * @return OK; BUSY while another link has the monitor, or while it streams; NOT_OPEN for a free monitor; RANGE for a
 *         channel beyond those of the `mod` line
 */
nfcp_status_t nfcp_monitor_set_channel(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp,
    uint8_t channel,
    lk_type_t type,
    const void *value);

/**
 * Starts the stream of the channels 0 to count - 1; a monitor that streams count channels already goes on unchanged
 *
 * @return OK; BUSY while another link has the monitor, or while it streams another count; NOT_OPEN for a free monitor;
 *         RANGE for 0, or if a channel below count is not set
 */
nfcp_status_t nfcp_monitor_start(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp,
    uint8_t count);

/**
 * Stops the stream and frees the monitor; no frame follows the return
 *
 * @return OK, also for a free monitor; BUSY while another link has it
 */
nfcp_status_t nfcp_monitor_stop(
    nfcp_monitor_t *monitor,
    nfcp_t *nfcp);

/**
 * Stops and frees every monitor of the link nfcp; no frame follows the return
 */
void nfcp_monitor_stop_all(nfcp_t *nfcp);
