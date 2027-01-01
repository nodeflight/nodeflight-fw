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

#include "core/identity.h"
#include "core/identity_commit.h"
#include "core/log.h"
#include "core/platform.h"
#include "core/version.h"
#include "lib/sha256.h"

#include "tinyprintf.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>

/* ELF note type of a build ID */
#define IDENTITY_NT_GNU_BUILD_ID 3

/* Bounds of the build ID note, from the linker script */
extern const uint8_t __nf_build_id_start[];
extern const uint8_t __nf_build_id_end[];

typedef struct {
    char reason[IDENTITY_REASON_SIZE];
    /* Empty for a stop outside of a stage; a stage name is never empty */
    char stage[IDENTITY_STAGE_SIZE];
} identity_stop_t;

typedef struct {
    identity_stop_t stop;
    const char *path;
    uint32_t line;
} identity_stop_config_t;

static const char *const identity_reset_causes[] = {
    [PLATFORM_RESET_UNKNOWN] = "unknown",
    [PLATFORM_RESET_POWER_ON] = "power-on",
    [PLATFORM_RESET_BROWN_OUT] = "brown-out",
    [PLATFORM_RESET_PIN] = "pin",
    [PLATFORM_RESET_SOFTWARE] = "software",
    [PLATFORM_RESET_WATCHDOG] = "watchdog",
};

static identity_load_state_t identity_state;

/* Valid in every state: the stages started so far, which a stop or the end of the load leaves */
static uint16_t identity_stages_started;

/* The member in use follows from identity_state */
static union {
    /* IDENTITY_LOAD_RUNNING */
    sha256_t ctx;
    /* Every other state */
    struct {
        uint8_t digest[SHA256_SIZE];
        union {
            /* IDENTITY_LOAD_STOP_CONFIG */
            identity_stop_config_t config;
            /* IDENTITY_LOAD_STOP_LINK, IDENTITY_LOAD_STOP_CLIENTS */
            identity_stop_t start;
        } u;
    } done;
} identity_load;

void identity_init(
    void)
{
    identity_state = IDENTITY_LOAD_RUNNING;
    identity_stages_started = 0;
    sha256_init(&identity_load.ctx);
}

void identity_config_line(
    int argc,
    char *const *argv)
{
    const char *word;
    int i;

    for (i = 0; i < argc; i++) {
        for (word = argv[i]; *word != '\0'; word++) {
        }
        sha256_update(&identity_load.ctx, argv[i], word - argv[i]);
        sha256_update(&identity_load.ctx, (i + 1 < argc) ? " " : "\n", 1);
    }
}

/**
 * Computes the final digest; false if the load has ended before
 */
static bool identity_load_end(
    void)
{
    if (identity_state != IDENTITY_LOAD_RUNNING) {
        return false;
    }
    /* The digest takes the place of the state it is computed from, which sha256_final() allows */
    sha256_final(&identity_load.ctx, identity_load.done.digest);
    return true;
}

static void identity_stop_set(
    identity_stop_t *stop,
    const char *reason,
    const char *stage)
{
    tfp_snprintf(stop->reason, IDENTITY_REASON_SIZE, "%s", reason);
    tfp_snprintf(stop->stage, IDENTITY_STAGE_SIZE, "%s", (stage != NULL) ? stage : "");
}

/**
 * Sets the state after the digest and the stop details, which other tasks read once they see the state
 */
static void identity_load_publish(
    identity_load_state_t state)
{
    /* A single core: the compiler, not the CPU, could move the stores of the details past the state */
    atomic_signal_fence(memory_order_release);
    identity_state = state;
}

void identity_stage_started(
    void)
{
    if (identity_state == IDENTITY_LOAD_RUNNING && identity_stages_started < UINT16_MAX) {
        identity_stages_started++;
    }
}

void identity_load_complete(
    void)
{
    if (identity_load_end()) {
        identity_load_publish(IDENTITY_LOAD_COMPLETE);
    }
}

void identity_load_stop_config(
    const char *path,
    uint32_t line,
    const char *reason,
    const char *stage)
{
    if (identity_load_end()) {
        identity_stop_set(&identity_load.done.u.config.stop, reason, stage);
        identity_load.done.u.config.path = path;
        identity_load.done.u.config.line = line;
        identity_load_publish(IDENTITY_LOAD_STOP_CONFIG);
    }
}

void identity_load_stop_link(
    const char *reason,
    const char *stage)
{
    if (identity_load_end()) {
        identity_stop_set(&identity_load.done.u.start, reason, stage);
        identity_load_publish(IDENTITY_LOAD_STOP_LINK);
    }
}

void identity_load_stop_clients(
    const char *reason,
    const char *stage)
{
    if (identity_load_end()) {
        identity_stop_set(&identity_load.done.u.start, reason, stage);
        identity_load_publish(IDENTITY_LOAD_STOP_CLIENTS);
    }
}

identity_load_state_t identity_get_load_state(
    void)
{
    return identity_state;
}

uint16_t identity_get_stages_started(
    void)
{
    return identity_stages_started;
}

const char *identity_get_load_reason(
    void)
{
    switch (identity_state) {
    case IDENTITY_LOAD_STOP_CONFIG:
        return identity_load.done.u.config.stop.reason;
    case IDENTITY_LOAD_STOP_LINK:
    case IDENTITY_LOAD_STOP_CLIENTS:
        return identity_load.done.u.start.reason;
    default:
        return NULL;
    }
}

const char *identity_get_load_stage(
    void)
{
    switch (identity_state) {
    case IDENTITY_LOAD_STOP_CONFIG:
        return identity_load.done.u.config.stop.stage;
    case IDENTITY_LOAD_STOP_LINK:
    case IDENTITY_LOAD_STOP_CLIENTS:
        return identity_load.done.u.start.stage;
    default:
        return NULL;
    }
}

const char *identity_get_load_path(
    uint32_t *line)
{
    if (identity_state != IDENTITY_LOAD_STOP_CONFIG) {
        return NULL;
    }
    *line = identity_load.done.u.config.line;
    return identity_load.done.u.config.path;
}

const uint8_t *identity_get_config_digest(
    void)
{
    return (identity_state == IDENTITY_LOAD_RUNNING) ? NULL : identity_load.done.digest;
}

uint8_t identity_get_build_id(
    const uint8_t **id)
{
    /* The note: name size, ID size and type as 32-bit words, the name "GNU\0", then the ID */
    const uint32_t *note = (const uint32_t *) __nf_build_id_start;

    if (__nf_build_id_end - __nf_build_id_start < 16 || note[0] != 4 || note[2] != IDENTITY_NT_GNU_BUILD_ID ||
        note[1] > (uint32_t) (__nf_build_id_end - __nf_build_id_start) - 16 || note[1] > UINT8_MAX) {
        return 0;
    }
    *id = (const uint8_t *) &note[4];
    return (uint8_t) note[1];
}

const char *identity_get_commit(
    void)
{
    return identity_commit;
}

/**
 * Writes len bytes as lowercase hex, terminated
 */
static void identity_hex(
    char *out,
    const uint8_t *bytes,
    uint8_t len)
{
    static const char digits[] = "0123456789abcdef";
    uint8_t i;

    for (i = 0; i < len; i++) {
        *out++ = digits[bytes[i] >> 4];
        *out++ = digits[bytes[i] & 15];
    }
    *out = '\0';
}

/**
 * Writes the line of the build
 */
static void identity_format_build(
    char *line,
    size_t size)
{
    const uint8_t *id = NULL;
    char hex[2 * 8 + 1];

    /* lld and GNU ld write 20 bytes for sha1; a missing or shorter ID gives zeros */
    if (identity_get_build_id(&id) < 8) {
        id = (const uint8_t *) "\0\0\0\0\0\0\0";
    }
    identity_hex(hex, id, 8);
    tfp_snprintf(line, size, "build: %s %s", hex, identity_commit);
}

/**
 * Writes the line of the load status
 */
static void identity_format_load(
    char *line,
    size_t size)
{
    const char *reason = identity_get_load_reason();
    /* The started stages keep running after a stop */
    const char *degraded = (identity_stages_started > 0) ? "degraded, " : "";
    uint32_t line_no;
    const char *path = identity_get_load_path(&line_no);

    if (reason == NULL) {
        tfp_snprintf(line, size, "load: %s", (identity_state == IDENTITY_LOAD_COMPLETE) ? "complete" : "running");
    } else if (path != NULL) {
        tfp_snprintf(line, size, "load: %sstop %s:%lu: %s", degraded, path, (unsigned long) line_no, reason);
    } else {
        tfp_snprintf(
            line,
            size,
            "load: %sstop %s: %s",
            degraded,
            (identity_state == IDENTITY_LOAD_STOP_LINK) ? "link" : "sch",
            reason);
    }
}

bool identity_format(
    uint8_t index,
    char *line,
    size_t size)
{
    char hex[2 * SHA256_SIZE + 1];
    const uint8_t *digest;

    switch (index) {
    case 0:
        tfp_snprintf(line, size, "reset: %s", identity_reset_causes[platform_get_reset_cause()]);
        return true;
    case 1:
        tfp_snprintf(line, size, "version: %d.%d", VERSION_MAJOR, VERSION_MINOR);
        return true;
    case 2:
        identity_format_build(line, size);
        return true;
    case 3:
        digest = identity_get_config_digest();
        identity_hex(hex, digest, (digest != NULL) ? SHA256_SIZE : 0);
        tfp_snprintf(line, size, "config: %s", hex);
        return true;
    case 4:
        identity_format_load(line, size);
        return true;
    default:
        return false;
    }
}

void identity_log(
    void)
{
    char line[LOG_MAX_LEN + 1];
    uint8_t i;

    for (i = 0; identity_format(i, line, sizeof(line)); i++) {
        log_synced_println("%s", line);
    }
}

void identity_log_degraded(
    void)
{
    const char *stage = identity_get_load_stage();

    if (stage == NULL || identity_stages_started == 0) {
        return;
    }
    if (stage[0] != '\0') {
        log_synced_println("WARNING: DEGRADED, stage %s not started", stage);
    } else {
        log_synced_println("WARNING: DEGRADED, stop outside a stage");
    }
}
