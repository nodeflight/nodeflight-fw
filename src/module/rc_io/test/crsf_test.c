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
 * Checks the module `crsf` in a loaded configuration: the test writes the bytes of a receiver to a socket, the serial
 * port of the module, and reads the outputs through their links.
 *
 * A frame that shall have no effect is followed by one of link statistics: once its link quality is there, the module
 * has handled both.
 */

#include "core/identity.h"
#include "core/link.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"
#include "lib/crc.h"

#include "greatest.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static const char crsf_test_cfg[] = "begin main 0.1\n"
                                    "per ser host_socket\n"
                                    "sch fast 1\n"
                                    "mod rx crsf ser fast 250\n"
                                    "end main\n";

/*
 * A frame with the raw channels 192, 992, 1792, 172, 1811, 0, 2047, 1, 2, 1024, 512, 991, 993, 1000, 1984 and 700 (172
 * to 1811 is full travel, 0 to 2047 the field), and one with RSSI -60 and -70 dBm, link quality 99 %, SNR -5 dB and
 * antenna 2 active. Encoded by a script with the CRC table of the specification, not by this firmware
 */
static const uint8_t crsf_test_channels[] = {0xc8, 0x18, 0x16, 0xc0, 0x00, 0x1f, 0xc0, 0x59, 0x31,
                                             0x71, 0x00, 0xfc, 0x3f, 0x00, 0x02, 0x00, 0x20, 0x80,
                                             0xbe, 0x17, 0x3e, 0xf4, 0x01, 0x9f, 0x57, 0x9a};
static const uint8_t crsf_test_statistics[] = {
    0xc8, 0x0c, 0x14, 0x3c, 0x46, 0x63, 0xfb, 0x01, 0x06, 0x03, 0x32, 0x64, 0x0a, 0xa1};

/* The same channels as values: full travel gives -1 to 1, the center exactly 0, extended travel is clamped */
static const float crsf_test_values[16] = {
    -800.0f / 819,
    0.0f,
    800.0f / 819,
    -1.0f,
    1.0f,
    -1.0f,
    1.0f,
    -1.0f,
    -1.0f,
    32.0f / 819,
    -480.0f / 819,
    -1.0f / 819,
    1.0f / 819,
    8.0f / 819,
    1.0f,
    -292.0f / 819};

static int crsf_test_fd;
static sc_t *crsf_test_sched;

static const float *crsf_test_ch[16];
static const float *crsf_test_quality;
static const float *crsf_test_rssi;
static const float *crsf_test_snr;
static const bool *crsf_test_failsafe;
static const bool *crsf_test_loss;

/* The runs of the schedule, and channel 1 as the last one saw it */
static volatile uint32_t crsf_test_runs;
static volatile float crsf_test_run_ch1;

static void crsf_test_tap_run(
    model_time_t start,
    void *storage)
{
    crsf_test_run_ch1 = *crsf_test_ch[0];
    crsf_test_runs++;
}

static sc_tap_t crsf_test_tap = {.run = crsf_test_tap_run};

static bool crsf_test_send(
    const void *data,
    size_t len)
{
    return write(crsf_test_fd, data, len) == (ssize_t) len;
}

/**
 * Writes a frame of type with a payload of size bytes, all of value fill
 *
 * @param crc_error value that is added to the CRC
 */
static bool crsf_test_send_filled(
    uint8_t type,
    uint8_t size,
    uint8_t fill,
    uint8_t crc_error)
{
    uint8_t frame[64];

    frame[0] = 0xc8;
    frame[1] = size + 2;
    frame[2] = type;
    memset(&frame[3], fill, size);
    frame[3 + size] = crc8(&frame[2], size + 1, 0, CRC8_POLY_DVB_S2) + crc_error;
    return crsf_test_send(frame, size + 4);
}

/**
 * Waits until the value is the expected one, at most 2 s
 */
static bool crsf_test_wait(
    const float *value,
    float expected)
{
    int i;

    for (i = 0; i < 2000 && *value != expected; i++) {
        rtos_delay(1);
    }
    return *value == expected;
}

/**
 * Sends link statistics of another quality than the present one, and waits until the module has taken them
 */
static bool crsf_test_sync(
    void)
{
    uint8_t quality = (*crsf_test_quality == 40.0f) ? 41 : 40;

    return crsf_test_send_filled(0x14, 10, quality, 0) && crsf_test_wait(crsf_test_quality, quality);
}

/**
 * Sets every channel to raw value 0, so the next channels show
 */
static bool crsf_test_clear(
    void)
{
    return crsf_test_send_filled(0x16, 22, 0, 0) && crsf_test_wait(crsf_test_ch[1], -1.0f) && crsf_test_sync();
}

static enum greatest_test_res crsf_test_expect_channels(
    void)
{
    int i;

    for (i = 0; i < 16; i++) {
        ASSERT_EQ(crsf_test_values[i], *crsf_test_ch[i]);
    }
    PASS();
}

/* First, before any channel frame: link statistics alone do not end the failsafe */
TEST crsf_test_start(
    void)
{
    ASSERT_EQ(0.0f, *crsf_test_quality);
    ASSERT_EQ(-255.0f, *crsf_test_rssi);
    ASSERT_EQ(-128.0f, *crsf_test_snr);
    ASSERT(crsf_test_sync());
    ASSERT(*crsf_test_failsafe);
    ASSERT(*crsf_test_loss);
    ASSERT_IN_RANGE(1.0f / 250, sc_get_period(crsf_test_sched), 1e-9f);
    PASS();
}

TEST crsf_test_known_frames(
    void)
{
    ASSERT(crsf_test_send(crsf_test_channels, sizeof(crsf_test_channels)));
    ASSERT(crsf_test_send(crsf_test_statistics, sizeof(crsf_test_statistics)));
    ASSERT(crsf_test_wait(crsf_test_quality, 99.0f));
    ASSERT(!*crsf_test_failsafe);
    ASSERT(!*crsf_test_loss);
    CHECK_CALL(crsf_test_expect_channels());
    ASSERT_EQ(-70.0f, *crsf_test_rssi);
    ASSERT_EQ(-5.0f, *crsf_test_snr);
    PASS();
}

/* Each channel frame triggers a run, and the run sees its values */
TEST crsf_test_trigger(
    void)
{
    uint32_t runs;
    uint8_t i;

    ASSERT(crsf_test_clear());
    runs = crsf_test_runs;
    for (i = 1; i <= 20; i++) {
        ASSERT(crsf_test_send_filled(0x16, 22, i, 0));
        rtos_delay(3);
    }
    ASSERT(crsf_test_wait((const float *) &crsf_test_run_ch1, ((20 | 20 << 8) % 2048 - 992) / 819.0f));
    ASSERT(crsf_test_runs - runs >= 20);
    PASS();
}

TEST crsf_test_ignored(
    uint8_t type,
    uint8_t size,
    uint8_t crc_error)
{
    ASSERT(crsf_test_clear());
    ASSERT(crsf_test_send_filled(type, size, 0x55, crc_error));
    ASSERT(crsf_test_sync());
    ASSERT_EQ(-1.0f, *crsf_test_ch[0]);
    ASSERT_EQ(-1.0f, *crsf_test_ch[15]);
    PASS();
}

/* A payload with more fields than the type has today */
TEST crsf_test_longer(
    void)
{
    ASSERT(crsf_test_clear());
    ASSERT(crsf_test_send_filled(0x16, 60, 0xff, 0));
    ASSERT(crsf_test_sync());
    ASSERT_EQ(1.0f, *crsf_test_ch[15]);
    PASS();
}

/* The two parts of a frame arrive in reads of their own, for every split */
TEST crsf_test_split(
    void)
{
    size_t split;

    for (split = 1; split < sizeof(crsf_test_channels); split++) {
        ASSERT(crsf_test_clear());
        ASSERT(crsf_test_send(crsf_test_channels, split));
        rtos_delay(3);
        ASSERT_EQ(-1.0f, *crsf_test_ch[0]);
        ASSERT(crsf_test_send(&crsf_test_channels[split], sizeof(crsf_test_channels) - split));
        ASSERT(crsf_test_wait(crsf_test_ch[0], crsf_test_values[0]));
        CHECK_CALL(crsf_test_expect_channels());
    }
    PASS();
}

/* The start of a frame lies in bytes that begin no frame, or that promise a longer one */
TEST crsf_test_resync(
    const uint8_t *noise,
    size_t len)
{
    int i;

    ASSERT(crsf_test_clear());
    ASSERT(crsf_test_send(noise, len));
    /* A false length covers up to 62 bytes, so the frames that complete them are part of the case */
    for (i = 0; i < 3; i++) {
        ASSERT(crsf_test_send(crsf_test_channels, sizeof(crsf_test_channels)));
    }
    ASSERT(crsf_test_wait(crsf_test_ch[0], crsf_test_values[0]));
    CHECK_CALL(crsf_test_expect_channels());
    ASSERT(crsf_test_sync());
    PASS();
}

/* The link statistics go on while the channels stop, as ExpressLRS does without a link */
TEST crsf_test_timeout(
    void)
{
    rtos_tick_t loss = 0;
    rtos_tick_t failsafe = 0;
    rtos_tick_t start;
    rtos_tick_t now;
    uint32_t runs;

    ASSERT(crsf_test_clear());
    /* From before the frame: the times below are lower bounds */
    start = rtos_tick_count();
    ASSERT(crsf_test_send(crsf_test_channels, sizeof(crsf_test_channels)));
    ASSERT(crsf_test_wait(crsf_test_ch[0], crsf_test_values[0]));
    ASSERT(!*crsf_test_loss);
    runs = crsf_test_runs;
    do {
        rtos_delay(20);
        now = rtos_tick_count();
        if (loss == 0 && *crsf_test_loss) {
            loss = now - start;
            ASSERT(!*crsf_test_failsafe);
        }
        if (*crsf_test_failsafe) {
            failsafe = now - start;
        } else {
            ASSERT(crsf_test_send_filled(0x14, 10, 50, 0));
        }
    } while (failsafe == 0 && now - start < rtos_ms_to_ticks(3000));
    ASSERT(loss >= rtos_ms_to_ticks(100) && loss < rtos_ms_to_ticks(500));
    ASSERT(failsafe >= rtos_ms_to_ticks(1000) && failsafe < rtos_ms_to_ticks(2000));
    /* A run per 100 ms, so the graph sees the loss */
    ASSERT(crsf_test_runs - runs >= 10);

    /* The channels hold, and the statistics are gone until the next frame of them */
    CHECK_CALL(crsf_test_expect_channels());
    ASSERT(crsf_test_wait(crsf_test_quality, 0.0f) || *crsf_test_quality == 50.0f);
    ASSERT(crsf_test_send(crsf_test_channels, sizeof(crsf_test_channels)));
    ASSERT(crsf_test_sync());
    ASSERT(!*crsf_test_failsafe);
    ASSERT(!*crsf_test_loss);
    PASS();
}

SUITE(crsf_suite)
{
    /* A sync byte alone, with a length of 62, 63, 1 and 0, the start of a frame, and other bytes */
    static const uint8_t sync[] = {0xc8};
    static const uint8_t length_max[] = {0xc8, 62};
    static const uint8_t length_over[] = {0xc8, 63};
    static const uint8_t length_1[] = {0xc8, 1};
    static const uint8_t length_0[] = {0xc8, 0};
    static const uint8_t other[] = {0x00, 0xee, 0x18, 0x16, 0xff};

    RUN_TEST(crsf_test_start);
    RUN_TEST(crsf_test_known_frames);
    RUN_TEST(crsf_test_trigger);

    greatest_set_test_suffix("crc_error");
    RUN_TESTp(crsf_test_ignored, 0x16, 22, 1);
    greatest_set_test_suffix("unknown_type");
    RUN_TESTp(crsf_test_ignored, 0x17, 22, 0);
    greatest_set_test_suffix("channels_short");
    RUN_TESTp(crsf_test_ignored, 0x16, 21, 0);
    greatest_set_test_suffix("statistics_short");
    RUN_TESTp(crsf_test_ignored, 0x14, 9, 0);
    greatest_set_test_suffix("no_payload");
    RUN_TESTp(crsf_test_ignored, 0x16, 0, 0);

    RUN_TEST(crsf_test_longer);
    RUN_TEST(crsf_test_split);

    greatest_set_test_suffix("sync");
    RUN_TESTp(crsf_test_resync, sync, sizeof(sync));
    greatest_set_test_suffix("length_max");
    RUN_TESTp(crsf_test_resync, length_max, sizeof(length_max));
    greatest_set_test_suffix("length_over");
    RUN_TESTp(crsf_test_resync, length_over, sizeof(length_over));
    greatest_set_test_suffix("length_1");
    RUN_TESTp(crsf_test_resync, length_1, sizeof(length_1));
    greatest_set_test_suffix("length_0");
    RUN_TESTp(crsf_test_resync, length_0, sizeof(length_0));
    greatest_set_test_suffix("cut_frame");
    RUN_TESTp(crsf_test_resync, crsf_test_channels, 10);
    greatest_set_test_suffix("other");
    RUN_TESTp(crsf_test_resync, other, sizeof(other));

    RUN_TEST(crsf_test_timeout);
}

GREATEST_MAIN_DEFS();

/**
 * Loads the configuration, connects to the port and finds the outputs
 */
static bool crsf_test_setup(
    void)
{
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    char name[16];
    lk_type_t type;
    int i;

    snprintf(addr.sun_path, sizeof(addr.sun_path), "/tmp/crsf_test.%d", (int) getpid());
    setenv("NODEFLIGHT_NFCP", addr.sun_path, 1);
    if (!test_disk_start()) {
        return false;
    }
    if (test_disk_load(crsf_test_cfg, sizeof(crsf_test_cfg) - 1) != 0) {
        fprintf(stderr, "[test error]: Cannot load: %s\n", identity_get_load_reason());
        return false;
    }
    crsf_test_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (connect(crsf_test_fd, (const struct sockaddr *) &addr, sizeof(addr)) != 0) {
        perror("[test error]: Cannot connect");
        return false;
    }
    unlink(addr.sun_path);

    for (i = 0; i < 16; i++) {
        snprintf(name, sizeof(name), "rx.ch%d", i + 1);
        crsf_test_ch[i] = lk_find(name, &type);
    }
    crsf_test_quality = lk_find("rx.link_quality", &type);
    crsf_test_rssi = lk_find("rx.rssi_dbm", &type);
    crsf_test_snr = lk_find("rx.snr", &type);
    crsf_test_failsafe = lk_find("rx.failsafe", &type);
    crsf_test_loss = lk_find("rx.signal_loss", &type);
    crsf_test_sched = sc_get("fast");
    sc_add_tap(crsf_test_sched, &crsf_test_tap);
    return true;
}

static void crsf_test_task(
    void *storage)
{
    if (!crsf_test_setup()) {
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(crsf_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, crsf_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
