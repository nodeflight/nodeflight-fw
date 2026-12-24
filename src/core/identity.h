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

#pragma once

#include <stdint.h>

/*
 * The identity of the device: the build ID of the firmware, the digest of the loaded configuration and the digest of
 * the parameters, beside the git commit of the build and the load status. The parameter digest is in core/param.h
 * (param_get_digest()). See docs/identity.md.
 */

/* Bytes of the reason of a load stop, with the terminator */
#define IDENTITY_REASON_SIZE 48

/* Bytes of the name of the block of a load stop, with the terminator */
#define IDENTITY_BLOCK_SIZE 32

typedef enum {
    /* Loading; the config digest is not final */
    IDENTITY_LOAD_RUNNING = 0,
    IDENTITY_LOAD_COMPLETE,
    /* Stopped at a rejected line of a configuration file: path, line and reason */
    IDENTITY_LOAD_STOP_CONFIG,
    /* Stopped at the end of a block, at the resolution of its links: reason */
    IDENTITY_LOAD_STOP_LINK,
    /* Stopped at the end of a block, at the start of its schedules: reason */
    IDENTITY_LOAD_STOP_CLIENTS,
} identity_load_state_t;

/**
 * Starts the load status and the config digest; called once before the first configuration file
 */
void identity_init(
    void);

/**
 * Adds an executed configuration line to the config digest: its words joined by one space, followed by a newline
 */
void identity_config_line(
    int argc,
    char *const *argv);

/**
 * Counts a started configuration block; a stop with started blocks is a degraded run
 */
void identity_block_started(
    void);

/**
 * Ends the load as complete
 *
 * The first end of a load counts; a later call changes nothing, as for the stops below.
 */
void identity_load_complete(
    void);

/**
 * Ends the load at a rejected line of a configuration file
 *
 * @param path kept as a pointer: the heap never frees, so the path of a loaded file stays valid
 * @param reason copied, cut to IDENTITY_REASON_SIZE - 1 characters
 * @param block name of the block that the stop leaves unstarted, copied, cut to IDENTITY_BLOCK_SIZE - 1 characters;
 *     NULL for a stop outside of a block
 */
void identity_load_stop_config(
    const char *path,
    uint32_t line,
    const char *reason,
    const char *block);

/**
 * Ends the load at the resolution of the links of a block
 */
void identity_load_stop_link(
    const char *reason,
    const char *block);

/**
 * Ends the load at the start of the schedules of a block
 */
void identity_load_stop_clients(
    const char *reason,
    const char *block);

/**
 * Returns the state of the load
 */
identity_load_state_t identity_get_load_state(
    void);

/**
 * Returns the number of started configuration blocks: so far while loading, at the end in every other state
 */
uint16_t identity_get_blocks_started(
    void);

/**
 * Returns the reason of a stopped load, or NULL while loading and after a complete load
 */
const char *identity_get_load_reason(
    void);

/**
 * Returns the name of the block that a stopped load leaves unstarted, "" for a stop outside of a block, or NULL while
 * loading and after a complete load
 */
const char *identity_get_load_block(
    void);

/**
 * Returns the path of the file of a load stopped at a configuration line, and its line, or NULL in any other state
 */
const char *identity_get_load_path(
    uint32_t *line);

/**
 * Returns the SHA-256 digest of the executed configuration lines, or NULL while loading
 */
const uint8_t *identity_get_config_digest(
    void);

/**
 * Returns the length of the build ID of the firmware, and points id at it; 0 if the program has no build ID note
 */
uint8_t identity_get_build_id(
    const uint8_t **id);

/**
 * Returns the git commit of the build, see identity_commit.h
 */
const char *identity_get_commit(
    void);

/**
 * Logs the build ID (first 8 bytes) and commit, the config digest and the load status, one line each
 */
void identity_log(
    void);

/**
 * Logs `WARNING: DEGRADED, block <name> not started`, or `WARNING: DEGRADED, stop outside a block`, after a stop with
 * started blocks; logs nothing in any other state
 */
void identity_log_degraded(
    void);
