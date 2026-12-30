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
 * Types of values and the layout of a sample, common to links, captures and the record format
 */

#pragma once

#include <stdint.h>

typedef enum lk_type_s {
    LK_TYPE_NULL = 0,
    LK_TYPE_FLOAT,
    LK_TYPE_BOOL,
    LK_TYPE_INT,
    /* arming_permit_t (lib/arming.h). Of module outputs only: no constant and no parameter has it, and it has no value
     * that a host reads. lib/arming.h checks it, nothing else reads it. */
    LK_TYPE_ARMING,
    /* heartbeat_t (lib/heartbeat.h). Of module outputs only and without a value, as LK_TYPE_ARMING. The two types do
     * not connect: a heartbeat arms nothing, and a permit is no heartbeat */
    LK_TYPE_HEARTBEAT,
    /* The type of a vector of floats is LK_TYPE_FLOAT_VECTOR(size). The size is part of the type, so vectors of two
     * sizes do not connect. Of module outputs only, as LK_TYPE_ARMING. The values are those of NFCP, one byte */
    LK_TYPE_FLOAT_VECTOR_BASE = 0x80,
    LK_TYPE_FLOAT_VECTOR_LAST = 0x90
} lk_type_t;

/** Type of a link to size floats, 2 to 16, in consecutive storage */
#define LK_TYPE_FLOAT_VECTOR(size) ((lk_type_t) (LK_TYPE_FLOAT_VECTOR_BASE + (size)))

typedef struct capture_sample_s capture_sample_t;

/**
 * A sample in the ring
 */
struct capture_sample_s {
    /*
     * Counts the sampled runs of the schedule from 0, one per decimation runs, dropped samples included. Wraps after
     * 2^32 - 1.
     */
    uint32_t number;
    /*
     * Time from the start of the run of the previous stored sample to the start of the run of this one, 0 for the first
     * sample. After a gap it covers the dropped samples too, so the sum of the times stays the time since the first
     * sample. Valid below 2^32 us, about 71 minutes.
     */
    uint32_t time_us;
    /* One word per channel, as param_value_to_word() */
    uint32_t values[];
};

/**
 * Returns the size of a sample in the ring, in words
 */
static inline uint32_t capture_sample_words(
    uint8_t channel_count)
{
    return sizeof(capture_sample_t) / sizeof(uint32_t) + channel_count;
}
