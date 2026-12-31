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
 * Checks the module `fport` in a loaded configuration: the test writes control frames to a socket, the serial port of
 * the module, and reads the outputs through their links.
 */

#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/log.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "lib/hdlc.h"
#include "common/receiver/fport_md.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define FPORT_TEST_CH17 0x01
#define FPORT_TEST_CH18 0x02

static const char fport_test_cfg[] = "begin main 0.1\n"
                                     "per ser host_socket\n"
                                     "sch fast 1\n"
                                     "mod rx fport ser fast\n"
                                     "end main\n";

/*
 * The raw channels 192, 992, 1792, 172, 1811, 0, 2047, 1, 2, 1024, 512, 991, 993, 1000, 1984 and 700, packed by a
 * script, not by this firmware, and their values
 */
static const uint8_t fport_test_channels[22] = {0xc0, 0x00, 0x1f, 0xc0, 0x59, 0x31, 0x71, 0x00, 0xfc, 0x3f, 0x00,
                                                0x02, 0x00, 0x20, 0x80, 0xbe, 0x17, 0x3e, 0xf4, 0x01, 0x9f, 0x57};
static const float fport_test_values[16] = {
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

static int fport_test_fd;
static sc_t *fport_test_sched;

static const float *fport_test_ch[16];
static const bool *fport_test_ch17;
static const bool *fport_test_ch18;
static const float *fport_test_rssi;
static const bool *fport_test_failsafe;
static const bool *fport_test_loss;

/**
 * Writes a frame
 *
 * @param body length, type and data, at most 26 bytes
 * @param sum_error value that is added to the checksum
 */
static bool fport_test_send_frame(
    const uint8_t *body,
    int size,
    uint8_t sum_error)
{
    /* Boundary, body and checksum, stuffed */
    uint8_t frame[1 + 2 * 27 + 1];
    uint16_t sum = 0;
    int len;
    int i;

    frame[0] = HDLC_FRAME_BOUNDARY;
    memcpy(&frame[1], body, size);
    for (i = 0; i < size; i++) {
        sum += body[i];
        sum = (sum & 0xff) + (sum >> 8);
    }
    frame[1 + size] = 0xff - sum + sum_error;
    len = hdlc_frame_stuff(&frame[1], size + 1);
    return len > 0 && write(fport_test_fd, frame, 1 + len) == 1 + len;
}

/**
 * Writes a control frame
 *
 * @param sum_error value that is added to the checksum
 */
static bool fport_test_send(
    uint8_t flags,
    uint8_t rssi,
    uint8_t sum_error)
{
    /* Length, type, channels, flags and RSSI */
    uint8_t body[26] = {25, 0x00};

    memcpy(&body[2], fport_test_channels, sizeof(fport_test_channels));
    body[24] = flags;
    body[25] = rssi;
    return fport_test_send_frame(body, sizeof(body), sum_error);
}

/* A control frame with a wrong checksum */
static bool fport_test_send_damaged(
    void)
{
    return fport_test_send(0, 31, 1);
}

/* A valid downlink frame, which has no channels */
static bool fport_test_send_downlink(
    void)
{
    static const uint8_t body[9] = {8, 0x01, 0x10, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};

    return fport_test_send_frame(body, sizeof(body), 0);
}

/* Bytes without a frame boundary */
static bool fport_test_send_noise(
    void)
{
    static const uint8_t noise[7] = {0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55};

    return write(fport_test_fd, noise, sizeof(noise)) == sizeof(noise);
}

/**
 * Waits until the module has taken a frame with this RSSI, at most 2 s
 */
static bool fport_test_wait(
    uint8_t rssi)
{
    int i;

    for (i = 0; i < 2000 && *fport_test_rssi != (float) rssi; i++) {
        rtos_delay(1);
    }
    return *fport_test_rssi == (float) rssi;
}

/* First, before any frame */
TEST fport_test_start(
    void)
{
    ASSERT(!*fport_test_ch17);
    ASSERT(!*fport_test_ch18);
    ASSERT(*fport_test_failsafe);
    ASSERT(*fport_test_loss);
    PASS();
}

/* @verifies nffwcom-rcv-2@1 */
TEST fport_test_analog(
    void)
{
    int i;

    /* The RSSI needs an escape */
    ASSERT(fport_test_send(0, 0x7e, 0));
    ASSERT(fport_test_wait(0x7e));
    for (i = 0; i < 16; i++) {
        ASSERT_EQ(fport_test_values[i], *fport_test_ch[i]);
    }
    PASS();
}

/**
 * The digital channels, each alone and together
 *
 * @verifies nffwcom-rcv-2@1
 */
TEST fport_test_flags(
    void)
{
    static const uint8_t flags[] = {0, FPORT_TEST_CH17, FPORT_TEST_CH18, FPORT_TEST_CH17 | FPORT_TEST_CH18, 0};
    uint8_t i;

    for (i = 0; i < sizeof(flags); i++) {
        ASSERT(fport_test_send(flags[i], i + 1, 0));
        ASSERT(fport_test_wait(i + 1));
        ASSERT_EQ((flags[i] & FPORT_TEST_CH17) != 0, *fport_test_ch17);
        ASSERT_EQ((flags[i] & FPORT_TEST_CH18) != 0, *fport_test_ch18);
    }
    PASS();
}

TEST fport_test_checksum(
    void)
{
    ASSERT(fport_test_send(0, 10, 0));
    ASSERT(fport_test_wait(10));
    ASSERT(fport_test_send(FPORT_TEST_CH17, 11, 1));
    ASSERT(fport_test_send(FPORT_TEST_CH18, 12, 0));
    ASSERT(fport_test_wait(12));
    ASSERT(!*fport_test_ch17);
    ASSERT(*fport_test_ch18);
    PASS();
}

/* Without frames both flags are set; the channels hold */
TEST fport_test_timeout(
    void)
{
    int i;

    ASSERT(fport_test_send(FPORT_TEST_CH17, 20, 0));
    ASSERT(fport_test_wait(20));
    for (i = 0; i < 2000 && !(*fport_test_failsafe && *fport_test_loss); i++) {
        rtos_delay(1);
    }
    ASSERT(*fport_test_failsafe);
    ASSERT(*fport_test_loss);
    ASSERT(*fport_test_ch17);
    ASSERT_EQ(fport_test_values[2], *fport_test_ch[2]);
    PASS();
}

/* Data without a valid control frame does not delay the loss, and the next control frame ends it */
TEST fport_test_no_channels(
    bool (*send)(void))
{
    rtos_tick_t start;
    rtos_tick_t elapsed;
    sc_timing_t before;
    sc_timing_t after;

    /* From before the frame: the time below is a lower bound */
    start = rtos_tick_count();
    ASSERT(fport_test_send(FPORT_TEST_CH17, 30, 0));
    ASSERT(fport_test_wait(30));
    ASSERT(!*fport_test_failsafe);
    ASSERT(!*fport_test_loss);
    do {
        ASSERT(send());
        rtos_delay(5);
        elapsed = rtos_tick_count() - start;
    } while (!*fport_test_loss && elapsed < rtos_ms_to_ticks(1000));
    ASSERT(*fport_test_loss);
    ASSERT(*fport_test_failsafe);
    ASSERT(elapsed >= rtos_ms_to_ticks(50) && elapsed < rtos_ms_to_ticks(500));

    /* The schedule goes on, a run per 50 ms */
    sc_get_timing(fport_test_sched, &before);
    start = rtos_tick_count();
    while (rtos_tick_count() - start < rtos_ms_to_ticks(300)) {
        ASSERT(send());
        rtos_delay(5);
    }
    sc_get_timing(fport_test_sched, &after);
    ASSERT(after.runs - before.runs >= 3);
    ASSERT(*fport_test_loss);
    ASSERT_EQ(30.0f, *fport_test_rssi);
    ASSERT(*fport_test_ch17);

    /* The boundary that starts this frame ends the noise */
    ASSERT(fport_test_send(0, 32, 0));
    ASSERT(fport_test_wait(32));
    ASSERT(!*fport_test_failsafe);
    ASSERT(!*fport_test_loss);
    PASS();
}

/* A port that refuses each configure; it has no other function */
static int fport_test_refuse(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    return -1;
}

static if_serial_t fport_test_refused = {.configure = fport_test_refuse};

static char fport_test_log_line[LOG_MAX_LEN + 1];

static void fport_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    snprintf(fport_test_log_line, sizeof(fport_test_log_line), "%s", message);
}

/* The init fails with a config error, which stops a load: here the load is complete, and keeps its state */
TEST fport_test_configure_refused(
    void)
{
    static log_output_t output;
    md_arg_t args[2] = {
        [FPORT_ARG_SERIAL] = {.iface = test_if_handle(&fport_test_refused.header, PP_SERIAL)},
        [FPORT_ARG_SCHEDULE] = {.sched = NULL},
    };

    log_register(&output, fport_test_log_handler, NULL);
    ASSERT_EQ(-1, fport_init(NULL, NULL, args, test_alloc(fport_storage_size)));
    rtos_delay(20);
    ASSERT(strncmp(fport_test_log_line, "[config error]: ", 16) == 0);
    ASSERT(strstr(fport_test_log_line, ": Cannot configure serial port") != NULL);
    PASS();
}

SUITE(fport_suite)
{
    RUN_TEST(fport_test_start);
    RUN_TEST(fport_test_analog);
    RUN_TEST(fport_test_flags);
    RUN_TEST(fport_test_checksum);
    RUN_TEST(fport_test_timeout);
    RUN_TESTp(fport_test_no_channels, fport_test_send_damaged);
    RUN_TESTp(fport_test_no_channels, fport_test_send_downlink);
    RUN_TESTp(fport_test_no_channels, fport_test_send_noise);
    RUN_TEST(fport_test_configure_refused);
}

GREATEST_MAIN_DEFS();

/**
 * Loads the configuration, connects to the port and finds the outputs
 */
static bool fport_test_setup(
    void)
{
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    char name[16];
    lk_type_t type;
    int i;

    snprintf(addr.sun_path, sizeof(addr.sun_path), "/tmp/fport_test.%d", (int) getpid());
    setenv("NODEFLIGHT_NFCP", addr.sun_path, 1);
    if (!test_disk_start()) {
        return false;
    }
    if (test_disk_load(fport_test_cfg, sizeof(fport_test_cfg) - 1) != 0) {
        fprintf(stderr, "[test error]: Cannot load: %s\n", identity_get_load_reason());
        return false;
    }
    fport_test_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (connect(fport_test_fd, (const struct sockaddr *) &addr, sizeof(addr)) != 0) {
        perror("[test error]: Cannot connect");
        return false;
    }
    unlink(addr.sun_path);

    fport_test_sched = sc_get("fast");
    for (i = 0; i < 16; i++) {
        snprintf(name, sizeof(name), "rx.ch%d", i + 1);
        fport_test_ch[i] = lk_find(name, &type);
    }
    fport_test_ch17 = lk_find("rx.ch17", &type);
    if (type != LK_TYPE_BOOL) {
        fprintf(stderr, "[test error]: Expected bool output `rx.ch17`\n");
        return false;
    }
    fport_test_ch18 = lk_find("rx.ch18", &type);
    fport_test_rssi = lk_find("rx.rssi", &type);
    fport_test_failsafe = lk_find("rx.failsafe", &type);
    fport_test_loss = lk_find("rx.signal_loss", &type);
    return true;
}

static void fport_test_task(
    void *storage)
{
    if (!fport_test_setup()) {
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(fport_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, fport_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
