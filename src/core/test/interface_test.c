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
 * Checks if_create() of core/interface.c: an interface that fails after it claimed resources gives them back. The
 * peripheral host_pins of the native platform takes two pins; a second slot on the pin of the first fails. The
 * peripheral host_unusable takes two pins and its init fails. The pins pin_a00 .. pin_a15 of the native chip are
 * members 0 to 15 of unit 0, port a, with the numbers 0 to 15.
 *
 * @program-verifies nffwplt-per-2@1
 */

#include "core/interface.h"
#include "core/config.h"
#include "core/interface_types.h"
#include "core/log.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "core/test/test_disk.h"

#include "greatest.h"

#include <string.h>

static char interface_test_log_line[LOG_MAX_LEN + 1];

static void interface_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    snprintf(interface_test_log_line, sizeof(interface_test_log_line), "%s", message);
}

/* Returns 1 if pin num is claimed, by a claim of its own that it gives back */
static int interface_test_claimed(
    uint16_t num)
{
    const rs_id_t pin = {.kind = RS_TYPE_PIN, .num = num};
    if (!rs_allocate(pin)) {
        return 1;
    }
    rs_release(pin);
    return 0;
}

TEST interface_test_release_on_busy(
    void)
{
    char *busy[] = {"host_pins", "pin_a00", "pin_a00"};
    char *ok[] = {"host_pins", "pin_a00", "pin_a01"};
    char *again[] = {"host_pins2", "pin_a01", "pin_none"};
    if_header_t *iface;
    uint8_t unit;
    uint16_t member;
    char name[RS_NAME_LEN];

    rs_get_name((rs_id_t) {.kind = RS_TYPE_PIN, .num = 0}, name);
    ASSERT_STR_EQ("pin_a00", name);
    ASSERT_EQ(NULL, if_create(3, busy, PP_NONE));
    /* The pin of the first slot is free again, and the failed attempt left nothing on the second */
    ASSERT_EQ(0, interface_test_claimed(0));
    ASSERT_EQ(0, interface_test_claimed(1));

    iface = if_create(3, ok, PP_NONE);
    ASSERT(iface != NULL);
    ASSERT_EQ(1, interface_test_claimed(0));
    ASSERT_EQ(1, interface_test_claimed(1));
    ASSERT_FALSE(if_rs_is_none(&iface->rscs[1]));
    ASSERT(if_rs_get_place(&iface->rscs[1], &unit, &member));
    ASSERT_EQ(0, unit);
    ASSERT_EQ(1, member);

    /* A claimed pin stays busy, and the refusal leaves the claims of the first interface alone */
    ASSERT_EQ(NULL, if_create(3, again, PP_NONE));
    ASSERT_EQ(1, interface_test_claimed(1));
    PASS();
}

/* Creates an interface that is expected to fail, and returns the line it logs, "" for none */
static const char *interface_test_log_failure(
    int argc,
    char *const *argv)
{
    interface_test_log_line[0] = '\0';
    if (if_create(argc, argv, PP_NONE) != NULL) {
        return "created";
    }
    rtos_delay(rtos_ms_to_ticks(20));
    return interface_test_log_line;
}

/* Before interface_test_release_on_busy(), which keeps the pins */
TEST interface_test_release_on_failed_init(
    void)
{
    char *unusable[] = {"host_unusable", "pin_a00", "pin_a01"};
    int i;

    /* The second attempt fails in the init as well: the first one keeps neither the pins nor the instance */
    for (i = 0; i < 2; i++) {
        ASSERT(strstr(interface_test_log_failure(3, unusable), ": Cannot init host_unusable") != NULL);
        ASSERT_EQ(0, interface_test_claimed(0));
        ASSERT_EQ(0, interface_test_claimed(1));
    }
    PASS();
}

TEST interface_test_bad_resource(
    void)
{
    /* pin_a02 is a pin of the chip but no option of host_pins2; pin_a0 and pin_b00 are no pins of the chip */
    char *other[] = {"host_pins2", "pin_a02", "pin_none"};
    char *short_name[] = {"host_pins2", "pin_none", "pin_a0"};
    char *no_port[] = {"host_pins2", "pin_b00", "pin_none"};

    ASSERT_EQ(NULL, if_create(3, other, PP_NONE));
    ASSERT_EQ(NULL, if_create(3, short_name, PP_NONE));
    ASSERT_EQ(NULL, if_create(3, no_port, PP_NONE));
    ASSERT_EQ(0, interface_test_claimed(2));
    PASS();
}

TEST interface_test_names(
    void)
{
    char name[RS_NAME_LEN];

    rs_get_name((rs_id_t) {.kind = RS_TYPE_PIN, .num = 15}, name);
    ASSERT_STR_EQ("pin_a15", name);
    rs_get_name((rs_id_t) {.kind = RS_TYPE_PIN, .num = RS_NUM_NONE}, name);
    ASSERT_STR_EQ("pin_none", name);
    /* A number beyond the units of the chip and a kind not on the chip have no name */
    rs_get_name((rs_id_t) {.kind = RS_TYPE_PIN, .num = 16}, name);
    ASSERT_STR_EQ("", name);
    rs_get_name((rs_id_t) {.kind = RS_TYPE_DMA, .num = 0}, name);
    ASSERT_STR_EQ("", name);
    PASS();
}

/* After interface_test_release_on_busy(), which created host_pins; its failed attempts before had not taken it */
TEST interface_test_peripheral_busy(
    void)
{
    char *same[] = {"host_pins", "pin_none", "pin_none"};

    /* No resource is claimed twice, so only the instance is the reason */
    ASSERT_EQ(NULL, if_create(3, same, PP_NONE));
    /* The refusal leaves the claims of the interface alone */
    ASSERT_EQ(1, interface_test_claimed(0));
    ASSERT_EQ(1, interface_test_claimed(1));
    PASS();
}

/* Creates host_pins2, so it comes last */
TEST interface_test_pin_none(
    void)
{
    char *none[] = {"host_pins2", "pin_none", "pin_none"};
    if_header_t *iface;
    uint8_t unit;
    uint16_t member;

    /* pin_none takes any number of slots, and has no place */
    iface = if_create(3, none, PP_NONE);
    ASSERT(iface != NULL);
    ASSERT(if_rs_is_none(&iface->rscs[0]));
    ASSERT_FALSE(if_rs_get_place(&iface->rscs[0], &unit, &member));
    PASS();
}

static uint32_t interface_test_lost;

static uint32_t interface_test_get_rx_lost(
    const if_serial_t *iface)
{
    return interface_test_lost;
}

/* Logs the ports with lost bytes, and returns the last line, "" for none */
static const char *interface_test_log_lost(
    void)
{
    interface_test_log_line[0] = '\0';
    if_log_rx_lost();
    rtos_delay(rtos_ms_to_ticks(20));
    return interface_test_log_line;
}

/* Only a serial port that counts and has lost bytes gets a line; host_pins and host_pins2 are none */
TEST interface_test_rx_lost(
    void)
{
    char *stdio[] = {"host_stdio"};
    if_serial_t *serial;

    ASSERT_STR_EQ("", interface_test_log_lost());
    serial = (if_serial_t *) if_create(1, stdio, PP_SERIAL);
    ASSERT(serial != NULL);
    ASSERT_STR_EQ("", interface_test_log_lost());
    serial->get_rx_lost = interface_test_get_rx_lost;
    ASSERT_STR_EQ("", interface_test_log_lost());
    interface_test_lost = 12;
    ASSERT_STR_EQ("[serial warning]: Lost bytes on host_stdio: 12", interface_test_log_lost());
    PASS();
}

SUITE(interface_suite)
{
    RUN_TEST(interface_test_release_on_failed_init);
    RUN_TEST(interface_test_release_on_busy);
    RUN_TEST(interface_test_peripheral_busy);
    RUN_TEST(interface_test_bad_resource);
    RUN_TEST(interface_test_names);
    RUN_TEST(interface_test_pin_none);
    RUN_TEST(interface_test_rx_lost);
}

GREATEST_MAIN_DEFS();

static void interface_test_task(
    void *storage)
{
    static log_output_t output;

    /* The error path of if_create() reports through cf_error(), which needs the location of a loaded file */
    if (!test_disk_start() || test_disk_load("# no lines\n", 11) != 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    log_register(&output, interface_test_log_handler, NULL);
    RUN_SUITE(interface_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, interface_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
