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
 * test_usb - disconnects the USB device and connects it again, for the script tools/board/usb_functions_tests.py
 *
 *   mod <name> test_usb <run>
 */

#include "core/link.h"
#include "core/module.h"
#include "integration/rtos.h"
#include "management/usb/usb_device.h"
#include "target/driver_test/test_usb_md.h"

#include <stdint.h>

/* Not in integration/sys_allocation.h, which has the tasks of the firmware */
#define SYS_ALLOCATION_MD_TEST_USB "test_usb", 128, 1

#define TEST_USB_POLL_MS 10

typedef struct test_usb_s {
    const int32_t *run;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(TEST_USB) task_stack;
} test_usb_t;

MD_STORAGE(test_usb, test_usb_t);

static void test_usb_task(
    void *storage)
{
    const test_usb_t *test = storage;
    int32_t last = *test->run;

    for (;;) {
        if (*test->run != last) {
            last = *test->run;
            /* The firmware calls it from the load only. It notifies the USB task, which any task may do; the port of
             * NFCP is registered, else no parameter would have changed */
            usb_device_reconnect();
        }
        rtos_delay(rtos_ms_to_ticks(TEST_USB_POLL_MS));
    }
}

int test_usb_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_usb_t *test = storage;

    if (lk_request(args[TEST_USB_ARG_RUN].name, LK_TYPE_INT, (const void **) &test->run) < 0) {
        return -1;
    }
    return RTOS_TASK_MODULE(TEST_USB, name, &test->task, &test->task_stack, test_usb_task, test);
}
