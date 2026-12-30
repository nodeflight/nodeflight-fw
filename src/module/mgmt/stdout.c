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

/**
 * Stdout - handle status output over serial port
 *
 * It is intended for status from other modules, where status isn't required for real time handling.
 *
 * To send information out over this port, use the log_println() function available in core/log.
 */

#include "core/module.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/config.h"
#include "integration/rtos.h"

#include "core/log.h"
#include "module/mgmt/stdout_md.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "tinyprintf.h"

/* The longest line with its terminator: the longest time of a 32-bit tick, a full task name and a full log text */
#define STDOUT_LINE_SIZE (sizeof("1193:02:47.295  : \n") + configMAX_TASK_NAME_LEN - 1 + LOG_MAX_LEN)

/* The format pads a shorter name to 16 characters */
_Static_assert(
    configMAX_TASK_NAME_LEN > 16,
    "Task name shorter than its column");

typedef struct stdout_s stdout_t;

struct stdout_s {
    log_output_t output;
    if_serial_t *iface;
    char buffer[STDOUT_LINE_SIZE];
};

static void stdout_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage);

MD_STORAGE(stdout, stdout_t);

int stdout_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    stdout_t *out_if = storage;

    out_if->iface = IF_SERIAL(args[STDOUT_ARG_SERIAL].iface);

    if (out_if->iface->configure(
            out_if->iface,
            &(const if_serial_cf_t) {
                .baudrate = 1000000,
                .tx_buf_size = STDOUT_LINE_SIZE,
                .rx_buf_size = 0,
                .flags = 0,
            }) != 0) {
        /* The load goes on: a stop here can take NFCP, and with it the way to correct the configuration */
        log_synced_println("[stdout error]: Cannot configure serial port");
        return 0;
    }

    log_register(&out_if->output, stdout_log_handler, out_if);

    return 0;
}

static void stdout_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    stdout_t *out_if = storage;
    int len;

    /* Make sure the output is ready... */

    len = tfp_snprintf(
        out_if->buffer,
        STDOUT_LINE_SIZE,
        "%3lu:%02lu:%02lu.%03lu  %-16s: %s\n",
        (unsigned long) (tick / (60 * 60 * 1000)),
        (unsigned long) ((tick / (60 * 1000)) % 60),
        (unsigned long) ((tick / 1000) % 60),
        (unsigned long) (tick % 1000),
        rtos_task_name(task),
        message);
    out_if->iface->tx_write(out_if->iface, out_if->buffer, len);
}
