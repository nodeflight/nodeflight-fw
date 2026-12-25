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
 * peripheral host_pins of the native platform takes two pins; a second slot on the pin of the first fails. The pins
 * pin_a00 .. pin_a15 of the native chip are members 0 to 15 of unit 0, port a.
 */

#include "core/interface.h"
#include "core/config.h"
#include "core/peripheral.h"
#include "core/resource.h"
#include "core/test/test_disk.h"

#include "greatest.h"

static int interface_test_claimed(
    const char *tag)
{
    return rs_get_state(rs_get_by_tag(tag))->count_allocated;
}

TEST interface_test_release_on_busy(
    void)
{
    char *busy[] = {"host_pins", "pin_a00", "pin_a00"};
    char *ok[] = {"host_pins", "pin_a00", "pin_a01"};
    char *again[] = {"host_pins", "pin_a01", "pin_none"};
    if_header_t *iface;
    uint8_t unit;
    uint16_t member;

    ASSERT(rs_get_by_tag("pin_a00") != NULL);
    ASSERT_EQ(NULL, if_create(3, busy, PP_NONE));
    /* The pin of the first slot is free again, and the failed attempt left nothing on the second */
    ASSERT_EQ(0, interface_test_claimed("pin_a00"));
    ASSERT_EQ(0, interface_test_claimed("pin_a01"));

    iface = if_create(3, ok, PP_NONE);
    ASSERT(iface != NULL);
    ASSERT_EQ(1, interface_test_claimed("pin_a00"));
    ASSERT_EQ(1, interface_test_claimed("pin_a01"));
    ASSERT_FALSE(if_rs_is_none(&iface->rscs[1]));
    ASSERT(if_rs_get_place(&iface->rscs[1], &unit, &member));
    ASSERT_EQ(0, unit);
    ASSERT_EQ(1, member);

    /* A claimed pin stays busy, and the refusal leaves the claims of the first interface alone */
    ASSERT_EQ(NULL, if_create(3, again, PP_NONE));
    ASSERT_EQ(1, interface_test_claimed("pin_a01"));
    PASS();
}

TEST interface_test_pin_none(
    void)
{
    char *none[] = {"host_pins", "pin_none", "pin_none"};
    if_header_t *iface;
    uint8_t unit;
    uint16_t member;

    /* pin_none takes any number of slots, and has no place */
    ASSERT(if_create(3, none, PP_NONE) != NULL);
    iface = if_create(3, none, PP_NONE);
    ASSERT(iface != NULL);
    ASSERT(if_rs_is_none(&iface->rscs[0]));
    ASSERT_FALSE(if_rs_get_place(&iface->rscs[0], &unit, &member));
    PASS();
}

SUITE(interface_suite)
{
    RUN_TEST(interface_test_release_on_busy);
    RUN_TEST(interface_test_pin_none);
}

GREATEST_MAIN_DEFS();

static void interface_test_task(
    void *storage)
{
    /* The error path of if_create() reports through cf_error(), which needs the location of a loaded file */
    if (!test_disk_start() || test_disk_load("# no lines\n", 11) != 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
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
