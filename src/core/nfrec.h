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
 * The record format `.nfrec` of docs/record_format.md: samples of a schedule in a file.
 *
 * The functions convert between the parts of a file and memory of the caller, and do no input or output. A file is
 * written front to back: the head, one entry per channel, then the samples. A reader needs one part in memory at a
 * time, at most NFREC_HEAD_SIZE_MAX, NFREC_CHANNEL_SIZE_MAX or nfrec_sample_size() bytes.
 */

#pragma once

#include "core/capture.h"
#include "core/link.h"
#include "lib/sha256.h"

#include <stdbool.h>
#include <stdint.h>

/* Longest name of a schedule or channel, in bytes */
#define NFREC_NAME_MAX 64

#define NFREC_BUILD_ID_MAX 20

/* Bytes of the head before the schedule name, and with the longest one */
#define NFREC_HEAD_FIXED    107
#define NFREC_HEAD_SIZE_MAX (NFREC_HEAD_FIXED + NFREC_NAME_MAX)

/* Bytes of the entry of a channel before its name, and with the longest one */
#define NFREC_CHANNEL_FIXED    2
#define NFREC_CHANNEL_SIZE_MAX (NFREC_CHANNEL_FIXED + NFREC_NAME_MAX)

/* A name with its terminator */
typedef char nfrec_name_t[NFREC_NAME_MAX + 1];

typedef struct nfrec_head_s nfrec_head_t;
typedef struct nfrec_channel_s nfrec_channel_t;

struct nfrec_head_s {
    /* 0 for a writer without a build ID; the bytes of build_id beyond are 0 */
    uint8_t build_id_len;
    uint8_t build_id[NFREC_BUILD_ID_MAX];
    uint8_t config_digest[SHA256_SIZE];
    uint8_t param_digest[SHA256_SIZE];
    /* Nominal period of the schedule in seconds, before decimation; 0 if unknown */
    float period_sec;
    /* Runs of the schedule per sample, from 1 */
    uint32_t decimation;
    uint8_t channel_count;
    /* Empty for samples of no schedule */
    nfrec_name_t schedule;
};

struct nfrec_channel_s {
    lk_type_t type;
    nfrec_name_t name;
};

typedef enum nfrec_status_s {
    NFREC_OK = 0,
    /* The part continues after the given bytes */
    NFREC_SHORT,
    /* Not a `.nfrec` file */
    NFREC_BAD_MAGIC,
    NFREC_BAD_VERSION,
    /* A field outside its defined set */
    NFREC_BAD_FIELD
} nfrec_status_t;

/**
 * Returns true for a name that a channel can have: 1 to NFREC_NAME_MAX bytes
 */
bool nfrec_name_fits(const char *name);

/**
 * Returns the size of the entry of a channel, in bytes
 */
uint32_t nfrec_channel_size(const char *name);

/**
 * Returns the size of a sample, in bytes
 */
uint32_t nfrec_sample_size(uint8_t channel_count);

/**
 * Writes the head
 *
 * @param dst room for NFREC_HEAD_SIZE_MAX bytes
 * @param channels_size sum of nfrec_channel_size() over the channels that follow
 * @return the number of bytes written
 */
uint32_t nfrec_encode_head(
    uint8_t *dst,
    const nfrec_head_t *head,
    uint32_t channels_size);

/**
 * Writes the entry of a channel
 *
 * @param dst room for NFREC_CHANNEL_SIZE_MAX bytes
 * @return the number of bytes written
 */
uint32_t nfrec_encode_channel(
    uint8_t *dst,
    const nfrec_channel_t *channel);

/**
 * Writes a sample
 *
 * @param dst room for nfrec_sample_size() bytes
 * @return the number of bytes written
 */
uint32_t nfrec_encode_sample(
    uint8_t *dst,
    const capture_sample_t *sample,
    uint8_t channel_count);

/**
 * Reads the head from the first len bytes of a file; NFREC_HEAD_SIZE_MAX bytes hold every head
 *
 * @param used receives the size of the head, the position of the first channel entry
 * @param samples receives the position of the first sample, at or after the end of the channel entries
 */
nfrec_status_t nfrec_decode_head(
    const uint8_t *src,
    uint32_t len,
    nfrec_head_t *head,
    uint32_t *used,
    uint32_t *samples);

/**
 * Reads the entry of a channel from len bytes; NFREC_CHANNEL_SIZE_MAX bytes hold every entry
 *
 * @param used receives the size of the entry
 */
nfrec_status_t nfrec_decode_channel(
    const uint8_t *src,
    uint32_t len,
    nfrec_channel_t *channel,
    uint32_t *used);

/**
 * Reads a sample from nfrec_sample_size() bytes; sample has room for channel_count values
 *
 * @param types value type per channel
 * @return NFREC_BAD_FIELD for a bool other than 0 and 1; the sample is complete then too
 */
nfrec_status_t nfrec_decode_sample(
    const uint8_t *src,
    const lk_type_t *types,
    uint8_t channel_count,
    capture_sample_t *sample);
