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
 * host_tty - a serial port on a terminal of the build machine, for the check of the driver tests without a board
 *
 * The environment variable with the name of the peripheral has the path of the terminal. Refuses the same settings as
 * the UART of the STM32F7 at a clock of 54 MHz, and has no baud rate beyond that: the other end sets the pace.
 */

#include "target/driver_test/native/host_tty.h"

#include "core/log.h"
#include "core/peripheral.h"
#include "integration/rtos.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#define HOST_TTY_RATE_MIN 824
#define HOST_TTY_RATE_MAX 3375000

static int host_tty_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    host_tty_if_t *tty = (host_tty_if_t *) iface;
    serial_rx_mode_t mode = {.wake = SERIAL_RX_WAKE_BYTE};

    /* Not log_synced_println(), as the drivers: a run of a test calls this from a task, where the native program does
     * not permit a log call that waits */
    if (config->baudrate < HOST_TTY_RATE_MIN || config->baudrate > HOST_TTY_RATE_MAX) {
        log_println("[tty error]: Baud rate %lu out of range", (unsigned long) config->baudrate);
        return -1;
    }
    if (config->rx_buf_size == 0) {
        return 0;
    }
    if (tty->rx_buf == NULL) {
        if (rtos_alloc((void **) &tty->rx_buf, config->rx_buf_size) < 0) {
            return -1;
        }
        tty->rx_buf_size = config->rx_buf_size;
    } else if (tty->rx_buf_size != config->rx_buf_size) {
        log_println("[tty error]: Other buffer size at second configure");
        return -1;
    }
    if (config->flags & IF_SERIAL_HAS_FRAME_DELIMITER) {
        mode.wake = SERIAL_RX_WAKE_DELIMITER;
        mode.u.delimiter = config->frame_delimiter;
    }
    serial_rx_init(&tty->rx, &mode, tty->rx_buf, tty->rx_buf_size);
    return 0;
}

static int host_tty_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    host_tty_if_t *tty = (host_tty_if_t *) iface;
    const uint8_t *src = buf;
    int left = bytes;
    ssize_t len;

    while (left > 0) {
        len = write(tty->fd, src, (size_t) left);
        if (len > 0) {
            src += len;
            left -= (int) len;
        } else if (len < 0 && errno == EAGAIN) {
            rtos_delay(1);
        } else if (len < 0 && errno != EINTR) {
            return -1;
        }
    }
    return bytes;
}

static void host_tty_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    /* The terminal has taken every byte of a write */
}

/** Moves to the ring what has arrived, as far as it has room */
static void host_tty_receive(
    host_tty_if_t *tty)
{
    uint8_t byte;

    while (!serial_rx_is_full(&tty->rx) && read(tty->fd, &byte, 1) == 1) {
        serial_rx_put(&tty->rx, byte);
    }
}

static int host_tty_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    host_tty_if_t *tty = (host_tty_if_t *) iface;
    rtos_tick_t start = rtos_tick_count();

    for (;;) {
        host_tty_receive(tty);
        if (!serial_rx_is_empty(&tty->rx)) {
            return serial_rx_get(&tty->rx, dst, dst_size);
        }
        if (rtos_tick_count() - start >= timeout) {
            return 0;
        }
        rtos_delay(1);
    }
}

int host_tty_init(
    if_header_t *iface)
{
    host_tty_if_t *tty = (host_tty_if_t *) iface;
    const char *path = getenv(iface->peripheral->tag);

    if (path == NULL) {
        log_synced_println("[tty error]: Missing environment variable %s", iface->peripheral->tag);
        return -1;
    }
    tty->fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (tty->fd < 0) {
        log_synced_println("[tty error]: Cannot open %s", path);
        return -1;
    }
    tty->header.configure = host_tty_configure;
    tty->header.tx_write = host_tty_tx_write;
    tty->header.tx_wait_done = host_tty_tx_wait_done;
    tty->header.rx_read = host_tty_rx_read;
    return 0;
}
