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

#include "core/nfrec.h"

#include <float.h>
#include <string.h>

#define NFREC_VERSION 1

/* 0x89 and the line end show a transfer that changed the bytes as text */
static const uint8_t nfrec_magic[8] = {0x89, 'N', 'F', 'R', 'E', 'C', '\r', '\n'};

static uint8_t *nfrec_put_u16(
    uint8_t *dst,
    uint16_t value)
{
    dst[0] = (uint8_t) (value >> 8);
    dst[1] = (uint8_t) value;
    return &dst[2];
}

static uint8_t *nfrec_put_u32(
    uint8_t *dst,
    uint32_t value)
{
    return nfrec_put_u16(nfrec_put_u16(dst, (uint16_t) (value >> 16)), (uint16_t) value);
}

static uint8_t *nfrec_put_bytes(
    uint8_t *dst,
    const void *src,
    uint32_t len)
{
    memcpy(dst, src, len);
    return &dst[len];
}

/**
 * Writes the length of a name in one byte, then the name
 */
static uint8_t *nfrec_put_name(
    uint8_t *dst,
    const char *name)
{
    uint8_t len = (uint8_t) strlen(name);

    dst[0] = len;
    return nfrec_put_bytes(&dst[1], name, len);
}

static uint16_t nfrec_get_u16(
    const uint8_t *src)
{
    return (uint16_t) (src[0] << 8 | src[1]);
}

static uint32_t nfrec_get_u32(
    const uint8_t *src)
{
    return (uint32_t) nfrec_get_u16(src) << 16 | nfrec_get_u16(&src[2]);
}

/**
 * Reads a name of len bytes, at most NFREC_NAME_MAX
 */
static nfrec_status_t nfrec_get_name(
    nfrec_name_t name,
    const uint8_t *src,
    uint8_t len)
{
    memcpy(name, src, len);
    name[len] = '\0';
    /* A 0x00 inside the name would end it early, and match a shorter one */
    return (strlen(name) == len) ? NFREC_OK : NFREC_BAD_FIELD;
}

bool nfrec_name_fits(
    const char *name)
{
    size_t len = strlen(name);

    return len >= 1 && len <= NFREC_NAME_MAX;
}

uint32_t nfrec_channel_size(
    const char *name)
{
    return NFREC_CHANNEL_FIXED + (uint32_t) strlen(name);
}

uint32_t nfrec_sample_size(
    uint8_t channel_count)
{
    return sizeof(uint32_t) * capture_sample_words(channel_count);
}

uint32_t nfrec_encode_head(
    uint8_t *dst,
    const nfrec_head_t *head,
    uint32_t channels_size)
{
    uint8_t *cur = dst;
    uint32_t period;

    memcpy(&period, &head->period_sec, sizeof(period));
    cur = nfrec_put_bytes(cur, nfrec_magic, sizeof(nfrec_magic));
    cur = nfrec_put_u16(cur, NFREC_VERSION);
    /* 255 channels of the longest name stay below 2^16 */
    cur = nfrec_put_u16(cur, (uint16_t) (NFREC_HEAD_FIXED + strlen(head->schedule) + channels_size));
    *cur++ = head->build_id_len;
    cur = nfrec_put_bytes(cur, head->build_id, NFREC_BUILD_ID_MAX);
    cur = nfrec_put_bytes(cur, head->config_digest, SHA256_SIZE);
    cur = nfrec_put_bytes(cur, head->param_digest, SHA256_SIZE);
    cur = nfrec_put_u32(cur, period);
    cur = nfrec_put_u32(cur, head->decimation);
    *cur++ = head->channel_count;
    cur = nfrec_put_name(cur, head->schedule);
    return (uint32_t) (cur - dst);
}

uint32_t nfrec_encode_channel(
    uint8_t *dst,
    const nfrec_channel_t *channel)
{
    dst[0] = (uint8_t) channel->type;
    return (uint32_t) (nfrec_put_name(&dst[1], channel->name) - dst);
}

uint32_t nfrec_encode_sample(
    uint8_t *dst,
    const capture_sample_t *sample,
    uint8_t channel_count)
{
    uint8_t *cur = dst;
    uint8_t i;

    cur = nfrec_put_u32(cur, sample->number);
    cur = nfrec_put_u32(cur, sample->time_us);
    for (i = 0; i < channel_count; i++) {
        cur = nfrec_put_u32(cur, sample->values[i]);
    }
    return (uint32_t) (cur - dst);
}

nfrec_status_t nfrec_decode_head(
    const uint8_t *src,
    uint32_t len,
    nfrec_head_t *head,
    uint32_t *used,
    uint32_t *samples)
{
    uint32_t period;
    uint8_t name_len;

    /* A file of another format gets its own status, whatever its length */
    if (memcmp(src, nfrec_magic, (len < sizeof(nfrec_magic)) ? len : sizeof(nfrec_magic)) != 0) {
        return NFREC_BAD_MAGIC;
    }
    if (len < 10) {
        return NFREC_SHORT;
    }
    if (nfrec_get_u16(&src[8]) != NFREC_VERSION) {
        return NFREC_BAD_VERSION;
    }
    if (len < NFREC_HEAD_FIXED) {
        return NFREC_SHORT;
    }
    head->build_id_len = src[12];
    memcpy(head->build_id, &src[13], NFREC_BUILD_ID_MAX);
    memcpy(head->config_digest, &src[33], SHA256_SIZE);
    memcpy(head->param_digest, &src[65], SHA256_SIZE);
    period = nfrec_get_u32(&src[97]);
    memcpy(&head->period_sec, &period, sizeof(period));
    head->decimation = nfrec_get_u32(&src[101]);
    head->channel_count = src[105];
    name_len = src[106];

    *used = NFREC_HEAD_FIXED + name_len;
    *samples = nfrec_get_u16(&src[10]);
    /* The compares of the period reject a NaN */
    if (head->build_id_len > NFREC_BUILD_ID_MAX || !(head->period_sec >= 0.0f) || !(head->period_sec <= FLT_MAX) ||
        head->decimation == 0 || head->channel_count == 0 || name_len > NFREC_NAME_MAX || *samples < *used) {
        return NFREC_BAD_FIELD;
    }
    if (len < *used) {
        return NFREC_SHORT;
    }
    return nfrec_get_name(head->schedule, &src[NFREC_HEAD_FIXED], name_len);
}

nfrec_status_t nfrec_decode_channel(
    const uint8_t *src,
    uint32_t len,
    nfrec_channel_t *channel,
    uint32_t *used)
{
    uint8_t name_len;

    if (len < NFREC_CHANNEL_FIXED) {
        return NFREC_SHORT;
    }
    name_len = src[1];
    if (src[0] < LK_TYPE_FLOAT || src[0] > LK_TYPE_INT || name_len == 0 || name_len > NFREC_NAME_MAX) {
        return NFREC_BAD_FIELD;
    }
    *used = NFREC_CHANNEL_FIXED + name_len;
    if (len < *used) {
        return NFREC_SHORT;
    }
    channel->type = (lk_type_t) src[0];
    return nfrec_get_name(channel->name, &src[NFREC_CHANNEL_FIXED], name_len);
}

nfrec_status_t nfrec_decode_sample(
    const uint8_t *src,
    const lk_type_t *types,
    uint8_t channel_count,
    capture_sample_t *sample)
{
    nfrec_status_t status = NFREC_OK;
    uint8_t i;

    sample->number = nfrec_get_u32(src);
    sample->time_us = nfrec_get_u32(&src[4]);
    for (i = 0; i < channel_count; i++) {
        sample->values[i] = nfrec_get_u32(&src[8 + 4 * i]);
        if (types[i] == LK_TYPE_BOOL && sample->values[i] > 1) {
            status = NFREC_BAD_FIELD;
        }
    }
    return status;
}
