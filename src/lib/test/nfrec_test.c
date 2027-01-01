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
 * Checks lib/nfrec.h against the example file of docs/record_format.md, which tools/nfrec_tests.py checks too: each
 * part is written and compared, read and compared, read from every shorter length, and read with each field outside
 * its set. The functions need no RTOS.
 */

#include "lib/nfrec.h"

#include "greatest.h"
#include "lib/test/test_guard.h"

#include <string.h>

/* The example of docs/record_format.md */
static const uint8_t nfrec_test_file[] = {
    0x89, 0x4e, 0x46, 0x52, 0x45, 0x43, 0x0d, 0x0a, 0x00, 0x01, 0x00, 0x81, 0x14, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
    0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0,
    0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0,
    0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xc0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0,
    0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0, 0xd0,
    0xd0, 0xd0, 0x39, 0x03, 0x12, 0x6f, 0x00, 0x00, 0x00, 0x02, 0x03, 0x04, 0x66, 0x61, 0x73, 0x74, 0x01, 0x06, 0x67,
    0x79, 0x72, 0x6f, 0x2e, 0x78, 0x02, 0x05, 0x61, 0x72, 0x6d, 0x65, 0x64, 0x03, 0x01, 0x6e, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x3f, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xff, 0xff, 0xff, 0xf9, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x02, 0xef, 0xbf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
};

/* The positions of the channels and of the samples in the example */
#define NFREC_TEST_CHANNELS 111
#define NFREC_TEST_SAMPLES  129

static const nfrec_channel_t nfrec_test_channels[] = {
    {LK_TYPE_FLOAT, "gyro.x"},
    {LK_TYPE_BOOL, "armed"},
    {LK_TYPE_INT, "n"},
};
#define NFREC_TEST_CHANNEL_COUNT 3

static const lk_type_t nfrec_test_types[NFREC_TEST_CHANNEL_COUNT] = {LK_TYPE_FLOAT, LK_TYPE_BOOL, LK_TYPE_INT};

/* The words of a capture_sample_t with the values of the example */
typedef uint32_t nfrec_test_sample_t[2 + NFREC_TEST_CHANNEL_COUNT];

/* 1.5, true and -7, then -0.5, false and 8 after a gap of two samples */
static const nfrec_test_sample_t nfrec_test_samples[] = {
    {0, 0, 0x3fc00000, 1, 0xfffffff9},
    {3, 751, 0xbf000000, 0, 8},
};

static void nfrec_test_head_init(
    nfrec_head_t *head)
{
    uint8_t i;

    memset(head, 0, sizeof(*head));
    head->build_id_len = NFREC_BUILD_ID_MAX;
    for (i = 0; i < NFREC_BUILD_ID_MAX; i++) {
        head->build_id[i] = 0x10 + i;
    }
    memset(head->config_digest, 0xc0, SHA256_SIZE);
    memset(head->param_digest, 0xd0, SHA256_SIZE);
    head->period_sec = 0.000125f;
    head->decimation = 2;
    head->channel_count = NFREC_TEST_CHANNEL_COUNT;
    strcpy(head->schedule, "fast");
}

TEST nfrec_test_encode(
    void)
{
    uint8_t file[sizeof(nfrec_test_file) + NFREC_CHANNEL_SIZE_MAX];
    nfrec_head_t head;
    uint32_t channels_size = 0;
    uint32_t len;
    uint32_t i;

    nfrec_test_head_init(&head);
    for (i = 0; i < NFREC_TEST_CHANNEL_COUNT; i++) {
        channels_size += nfrec_channel_size(nfrec_test_channels[i].name);
    }
    len = nfrec_encode_head(file, &head, channels_size);
    ASSERT_EQ(NFREC_TEST_CHANNELS, len);
    for (i = 0; i < NFREC_TEST_CHANNEL_COUNT; i++) {
        len += nfrec_encode_channel(&file[len], &nfrec_test_channels[i]);
    }
    ASSERT_EQ(NFREC_TEST_SAMPLES, len);
    for (i = 0; i < 2; i++) {
        len += nfrec_encode_sample(
            &file[len], (const capture_sample_t *) nfrec_test_samples[i], NFREC_TEST_CHANNEL_COUNT);
    }
    ASSERT_EQ(sizeof(nfrec_test_file), len);
    ASSERT_MEM_EQ(nfrec_test_file, file, len);
    PASS();
}

TEST nfrec_test_decode(
    void)
{
    nfrec_head_t expected;
    nfrec_head_t head;
    nfrec_channel_t channel;
    nfrec_test_sample_t sample;
    uint32_t samples;
    uint32_t used;
    uint32_t pos;
    uint32_t i;

    nfrec_test_head_init(&expected);
    memset(&head, 0, sizeof(head));
    ASSERT_EQ(NFREC_OK, nfrec_decode_head(nfrec_test_file, sizeof(nfrec_test_file), &head, &used, &samples));
    ASSERT_EQ(NFREC_TEST_CHANNELS, used);
    ASSERT_EQ(NFREC_TEST_SAMPLES, samples);
    ASSERT_MEM_EQ(expected.build_id, head.build_id, NFREC_BUILD_ID_MAX);
    ASSERT_EQ(expected.build_id_len, head.build_id_len);
    ASSERT_MEM_EQ(expected.config_digest, head.config_digest, SHA256_SIZE);
    ASSERT_MEM_EQ(expected.param_digest, head.param_digest, SHA256_SIZE);
    ASSERT(head.period_sec == expected.period_sec);
    ASSERT_EQ(expected.decimation, head.decimation);
    ASSERT_EQ(expected.channel_count, head.channel_count);
    ASSERT_STR_EQ(expected.schedule, head.schedule);

    pos = used;
    for (i = 0; i < NFREC_TEST_CHANNEL_COUNT; i++) {
        ASSERT_EQ(
            NFREC_OK, nfrec_decode_channel(&nfrec_test_file[pos], sizeof(nfrec_test_file) - pos, &channel, &used));
        ASSERT_EQ(nfrec_test_channels[i].type, channel.type);
        ASSERT_STR_EQ(nfrec_test_channels[i].name, channel.name);
        pos += used;
    }
    for (i = 0; i < 2; i++) {
        ASSERT_EQ(
            NFREC_OK,
            nfrec_decode_sample(
                &nfrec_test_file[pos], nfrec_test_types, NFREC_TEST_CHANNEL_COUNT, (capture_sample_t *) sample));
        ASSERT_MEM_EQ(nfrec_test_samples[i], sample, sizeof(sample));
        pos += nfrec_sample_size(NFREC_TEST_CHANNEL_COUNT);
    }
    ASSERT_EQ(sizeof(nfrec_test_file), pos);
    PASS();
}

/* A part of every shorter length is SHORT, and never read as complete */
TEST nfrec_test_decode_short(
    void)
{
    nfrec_head_t head;
    nfrec_channel_t channel;
    uint32_t samples;
    uint32_t used;
    uint32_t len;

    for (len = 0; len < NFREC_TEST_CHANNELS; len++) {
        ASSERT_EQ(NFREC_SHORT, nfrec_decode_head(nfrec_test_file, len, &head, &used, &samples));
    }
    ASSERT_EQ(NFREC_OK, nfrec_decode_head(nfrec_test_file, len, &head, &used, &samples));
    for (len = 0; len < 8; len++) {
        ASSERT_EQ(NFREC_SHORT, nfrec_decode_channel(&nfrec_test_file[NFREC_TEST_CHANNELS], len, &channel, &used));
    }
    ASSERT_EQ(NFREC_OK, nfrec_decode_channel(&nfrec_test_file[NFREC_TEST_CHANNELS], len, &channel, &used));
    PASS();
}

typedef struct {
    const char *name;
    /* The bytes at offset of the example, replaced */
    uint32_t offset;
    uint8_t len;
    uint8_t bytes[4];
    nfrec_status_t status;
} nfrec_test_change_t;

static const nfrec_test_change_t nfrec_test_head_changes[] = {
    {"magic", 0, 1, {0x88}, NFREC_BAD_MAGIC},
    {"line_end", 6, 1, {0x0a}, NFREC_BAD_MAGIC},
    {"version", 8, 2, {0, 2}, NFREC_BAD_VERSION},
    {"header_size", 10, 2, {0, NFREC_TEST_CHANNELS - 1}, NFREC_BAD_FIELD},
    {"build_id_len", 12, 1, {21}, NFREC_BAD_FIELD},
    {"period_nan", 97, 4, {0x7f, 0xc0, 0, 0}, NFREC_BAD_FIELD},
    {"period_inf", 97, 4, {0x7f, 0x80, 0, 0}, NFREC_BAD_FIELD},
    {"period_negative", 97, 4, {0xb9, 0x03, 0x12, 0x6f}, NFREC_BAD_FIELD},
    {"period_unknown", 97, 4, {0, 0, 0, 0}, NFREC_OK},
    {"decimation", 101, 4, {0, 0, 0, 0}, NFREC_BAD_FIELD},
    {"channel_count", 105, 1, {0}, NFREC_BAD_FIELD},
    {"schedule_len", 106, 1, {65}, NFREC_BAD_FIELD},
    {"schedule_nul", 108, 1, {0}, NFREC_BAD_FIELD},
};

static const nfrec_test_change_t nfrec_test_channel_changes[] = {
    {"type_none", 0, 1, {0}, NFREC_BAD_FIELD},
    {"type_unknown", 0, 1, {4}, NFREC_BAD_FIELD},
    {"name_empty", 1, 1, {0}, NFREC_BAD_FIELD},
    {"name_long", 1, 1, {65}, NFREC_BAD_FIELD},
    {"name_nul", 3, 1, {0}, NFREC_BAD_FIELD},
};

/* The bool of the example is at offset 12; its float and int take any bits */
static const nfrec_test_change_t nfrec_test_sample_changes[] = {
    {"bool_false", 12, 4, {0, 0, 0, 0}, NFREC_OK},
    {"bool_two", 12, 4, {0, 0, 0, 2}, NFREC_BAD_FIELD},
    {"bool_high_byte", 12, 4, {1, 0, 0, 0}, NFREC_BAD_FIELD},
    {"float_any", 8, 4, {0xff, 0xff, 0xff, 0xff}, NFREC_OK},
    {"int_any", 16, 4, {0x80, 0, 0, 0}, NFREC_OK},
};

/*
 * A sample fills its words and its bytes
 *
 * @verifies nffwlib-fn-2@1
 */
TEST nfrec_test_sample_bounds(
    void)
{
    TEST_GUARDED(uint8_t[4 * (2 + NFREC_TEST_CHANNEL_COUNT)]) bytes;
    TEST_GUARDED(nfrec_test_sample_t) sample;

    TEST_GUARD_SET(bytes);
    TEST_GUARD_SET(sample);
    ASSERT_EQ(
        sizeof(bytes.value),
        nfrec_encode_sample(bytes.value, (const capture_sample_t *) nfrec_test_samples[0], NFREC_TEST_CHANNEL_COUNT));
    ASSERT_EQ(
        NFREC_OK,
        nfrec_decode_sample(
            bytes.value, nfrec_test_types, NFREC_TEST_CHANNEL_COUNT, (capture_sample_t *) sample.value));
    ASSERT_MEM_EQ(nfrec_test_samples[0], sample.value, sizeof(sample.value));
    ASSERT_GUARD(bytes);
    ASSERT_GUARD(sample);
    PASS();
}

TEST nfrec_test_changed_sample(
    const nfrec_test_change_t *change)
{
    uint8_t src[4 * (2 + NFREC_TEST_CHANNEL_COUNT)];
    nfrec_test_sample_t sample;

    memcpy(src, &nfrec_test_file[NFREC_TEST_SAMPLES], sizeof(src));
    memcpy(&src[change->offset], change->bytes, change->len);
    ASSERT_EQ(
        change->status,
        nfrec_decode_sample(src, nfrec_test_types, NFREC_TEST_CHANNEL_COUNT, (capture_sample_t *) sample));
    PASS();
}

TEST nfrec_test_changed_head(
    const nfrec_test_change_t *change)
{
    uint8_t file[sizeof(nfrec_test_file)];
    nfrec_head_t head;
    uint32_t samples;
    uint32_t used;

    memcpy(file, nfrec_test_file, sizeof(file));
    memcpy(&file[change->offset], change->bytes, change->len);
    ASSERT_EQ(change->status, nfrec_decode_head(file, sizeof(file), &head, &used, &samples));
    PASS();
}

TEST nfrec_test_changed_channel(
    const nfrec_test_change_t *change)
{
    uint8_t entry[NFREC_CHANNEL_SIZE_MAX];
    nfrec_channel_t channel;
    uint32_t used;

    memset(entry, 'a', sizeof(entry));
    memcpy(entry, &nfrec_test_file[NFREC_TEST_CHANNELS], 8);
    memcpy(&entry[change->offset], change->bytes, change->len);
    ASSERT_EQ(change->status, nfrec_decode_channel(entry, sizeof(entry), &channel, &used));
    PASS();
}

/*
 * Names of 64 bytes, the longest, go through both directions
 *
 * @verifies nffwlib-fn-2@1
 */
TEST nfrec_test_long_names(
    void)
{
    TEST_GUARDED(uint8_t[NFREC_HEAD_SIZE_MAX]) buf;
    TEST_GUARDED(uint8_t[NFREC_CHANNEL_SIZE_MAX]) entry;
    TEST_GUARDED(nfrec_head_t) read_head;
    TEST_GUARDED(nfrec_channel_t) read_channel;
    nfrec_head_t head;
    nfrec_channel_t channel = {.type = LK_TYPE_INT};
    char name[NFREC_NAME_MAX + 2];
    uint32_t samples;
    uint32_t used;

    memset(name, 'n', sizeof(name));
    name[NFREC_NAME_MAX + 1] = '\0';
    ASSERT(!nfrec_name_fits(name));
    ASSERT(!nfrec_name_fits(""));
    name[NFREC_NAME_MAX] = '\0';
    ASSERT(nfrec_name_fits(name));

    TEST_GUARD_SET(buf);
    TEST_GUARD_SET(entry);
    TEST_GUARD_SET(read_head);
    TEST_GUARD_SET(read_channel);
    nfrec_test_head_init(&head);
    strcpy(head.schedule, name);
    ASSERT_EQ(NFREC_HEAD_SIZE_MAX, nfrec_encode_head(buf.value, &head, 0));
    ASSERT_EQ(NFREC_OK, nfrec_decode_head(buf.value, sizeof(buf.value), &read_head.value, &used, &samples));
    ASSERT_STR_EQ(name, read_head.value.schedule);

    strcpy(channel.name, name);
    ASSERT_EQ(NFREC_CHANNEL_SIZE_MAX, nfrec_encode_channel(entry.value, &channel));
    ASSERT_EQ(NFREC_OK, nfrec_decode_channel(entry.value, sizeof(entry.value), &read_channel.value, &used));
    ASSERT_STR_EQ(name, read_channel.value.name);
    ASSERT_GUARD(buf);
    ASSERT_GUARD(entry);
    ASSERT_GUARD(read_head);
    ASSERT_GUARD(read_channel);
    PASS();
}

SUITE(nfrec_suite)
{
    size_t i;

    RUN_TEST(nfrec_test_encode);
    RUN_TEST(nfrec_test_decode);
    RUN_TEST(nfrec_test_decode_short);
    for (i = 0; i < sizeof(nfrec_test_head_changes) / sizeof(nfrec_test_head_changes[0]); i++) {
        greatest_set_test_suffix(nfrec_test_head_changes[i].name);
        RUN_TEST1(nfrec_test_changed_head, &nfrec_test_head_changes[i]);
    }
    for (i = 0; i < sizeof(nfrec_test_channel_changes) / sizeof(nfrec_test_channel_changes[0]); i++) {
        greatest_set_test_suffix(nfrec_test_channel_changes[i].name);
        RUN_TEST1(nfrec_test_changed_channel, &nfrec_test_channel_changes[i]);
    }
    for (i = 0; i < sizeof(nfrec_test_sample_changes) / sizeof(nfrec_test_sample_changes[0]); i++) {
        greatest_set_test_suffix(nfrec_test_sample_changes[i].name);
        RUN_TEST1(nfrec_test_changed_sample, &nfrec_test_sample_changes[i]);
    }
    RUN_TEST(nfrec_test_sample_bounds);
    RUN_TEST(nfrec_test_long_names);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(nfrec_suite);
    GREATEST_MAIN_END();
}
