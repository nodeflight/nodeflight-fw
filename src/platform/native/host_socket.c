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
 * host_socket - a serial port on a Unix stream socket of the build machine
 *
 * The port listens on the path that the environment variable NODEFLIGHT_NFCP names, for one host at a time; another
 * one waits until the first has disconnected. Without the variable the port is closed: a read waits for its timeout
 * and a write is discarded, so a netlist with the port also runs without a host. It has no resources:
 *
 *   per nfcp_ser host_socket
 *   mod - nfcp nfcp_ser false
 *
 * A write blocks the process, not the task, while the host does not read: a simulation that is faster than the host
 * stands still in the meantime, and no byte is lost. A read polls the socket once per tick, as a system call that
 * blocks would stop every task.
 */

/* accept4(), ppoll() */
#define _GNU_SOURCE

#include "platform/native/host_socket.h"

#include "core/config.h"
#include "core/log.h"
#include "core/peripheral.h"
#include "integration/rtos.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define HOST_SOCKET_ENV "NODEFLIGHT_NFCP"

/* Hosts that wait while another one is connected */
#define HOST_SOCKET_BACKLOG 4

static int host_socket_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config);

static int host_socket_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes);

static void host_socket_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout);

static int host_socket_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout);

/**
 * Removes the socket file of a process that has ended
 *
 * @return false if the path is in use: by a process that listens, or by a file that is no socket
 */
static bool host_socket_remove_stale(
    const struct sockaddr_un *addr)
{
    struct stat st;
    int err;
    int fd;

    if (lstat(addr->sun_path, &st) != 0) {
        /* Another error than a missing file is left to bind() */
        return true;
    }
    if (!S_ISSOCK(st.st_mode)) {
        return false;
    }
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return false;
    }
    err = (connect(fd, (const struct sockaddr *) addr, sizeof(*addr)) == 0) ? 0 : errno;
    close(fd);
    /* Only a file that no process listens on refuses */
    return err == ECONNREFUSED && unlink(addr->sun_path) == 0;
}

/**
 * Listens on a path
 *
 * @return the file descriptor, or -1 after a configuration error
 */
static int host_socket_listen(
    const char *path)
{
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    int fd;

    if (strlen(path) >= sizeof(addr.sun_path)) {
        cf_error("Socket path >%uB", (unsigned int) sizeof(addr.sun_path) - 1);
        return -1;
    }
    strcpy(addr.sun_path, path);
    if (!host_socket_remove_stale(&addr)) {
        cf_error("Socket path in use");
        return -1;
    }
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0 || bind(fd, (const struct sockaddr *) &addr, sizeof(addr)) != 0 ||
        listen(fd, HOST_SOCKET_BACKLOG) != 0) {
        cf_error("Socket error %d", errno);
        if (fd >= 0) {
            close(fd);
        }
        return -1;
    }
    return fd;
}

int host_socket_init(
    if_header_t *iface)
{
    host_socket_if_t *sock = (host_socket_if_t *) iface;
    const char *path = getenv(HOST_SOCKET_ENV);
    int fd;

    sock->header.configure = host_socket_configure;
    sock->header.tx_write = host_socket_tx_write;
    sock->header.tx_wait_done = host_socket_tx_wait_done;
    sock->header.rx_read = host_socket_rx_read;
    sock->delimiter = -1;

    if (path == NULL) {
        sock->tag = HOST_SOCKET_CLOSED;
        log_synced_println("host_socket: closed, no " HOST_SOCKET_ENV);
        return 0;
    }
    fd = host_socket_listen(path);
    if (fd < 0) {
        return -1;
    }
    sock->tag = HOST_SOCKET_LISTENING;
    sock->u.listening.listen_fd = fd;
    return 0;
}

int host_socket_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    host_socket_if_t *sock = (host_socket_if_t *) iface;

    /* Has no ring, but refuses what a UART refuses: the test of a module then finds it, not the board */
    if (config->tx_buf_size == 1) {
        log_synced_println("[socket error]: TX buffer size 1, minimum 2");
        return -1;
    }

    sock->delimiter = (config->flags & IF_SERIAL_HAS_FRAME_DELIMITER) ? config->frame_delimiter : -1;
    return 0;
}

/**
 * Accepts a host that waits, if any
 */
static void host_socket_accept(
    host_socket_if_t *sock)
{
    int listen_fd = sock->u.listening.listen_fd;
    int fd = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);

    if (fd < 0) {
        return;
    }
    rtos_critical_enter();
    sock->tag = HOST_SOCKET_CONNECTED;
    sock->u.connected.listen_fd = listen_fd;
    sock->u.connected.fd = fd;
    sock->u.connected.pos = 0;
    sock->u.connected.len = 0;
    rtos_critical_exit();
}

/**
 * Closes the connection and listens again
 */
static void host_socket_disconnect(
    host_socket_if_t *sock)
{
    int listen_fd = sock->u.connected.listen_fd;

    rtos_critical_enter();
    close(sock->u.connected.fd);
    sock->tag = HOST_SOCKET_LISTENING;
    sock->u.listening.listen_fd = listen_fd;
    rtos_critical_exit();
}

/**
 * Receives what has arrived, to the empty buffer
 *
 * @return false if the host has disconnected
 */
static bool host_socket_receive(
    host_socket_if_t *sock)
{
    ssize_t len = recv(sock->u.connected.fd, sock->u.connected.buffer, HOST_SOCKET_RX_SIZE, MSG_DONTWAIT);

    if (len > 0) {
        sock->u.connected.pos = 0;
        sock->u.connected.len = (uint16_t) len;
        return true;
    }
    return len < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
}

/**
 * Moves received bytes to dst, up to the frame delimiter
 *
 * @return the number of bytes
 */
static int host_socket_take(
    host_socket_if_t *sock,
    uint8_t *dst,
    int dst_size)
{
    int count = 0;

    while (count < dst_size && sock->u.connected.pos < sock->u.connected.len) {
        dst[count] = sock->u.connected.buffer[sock->u.connected.pos++];
        if (dst[count++] == sock->delimiter) {
            break;
        }
    }
    return count;
}

int host_socket_rx_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    host_socket_if_t *sock = (host_socket_if_t *) iface;
    rtos_tick_t start = rtos_tick_count();
    int count;

    if (sock->tag == HOST_SOCKET_CLOSED) {
        rtos_delay(timeout);
        return 0;
    }
    for (;;) {
        if (sock->tag == HOST_SOCKET_LISTENING) {
            host_socket_accept(sock);
        }
        if (sock->tag == HOST_SOCKET_CONNECTED) {
            if (sock->u.connected.pos == sock->u.connected.len && !host_socket_receive(sock)) {
                host_socket_disconnect(sock);
                /* Ends a frame that the host left incomplete, which the next one would continue */
                if (sock->delimiter >= 0 && dst_size > 0) {
                    dst[0] = (uint8_t) sock->delimiter;
                    return 1;
                }
            } else {
                count = host_socket_take(sock, dst, dst_size);
                if (count > 0) {
                    return count;
                }
            }
        }
        if (rtos_tick_count() - start >= timeout) {
            return 0;
        }
        rtos_delay(1);
    }
}

/**
 * Waits until the connection takes bytes, or has ended
 *
 * The critical section of the caller blocks the signals. Those that end the process are let through, as the host may
 * never read.
 */
static void host_socket_wait_writable(
    int fd)
{
    struct pollfd pfd = {.fd = fd, .events = POLLOUT};
    sigset_t mask;

    pthread_sigmask(SIG_SETMASK, NULL, &mask);
    sigdelset(&mask, SIGHUP);
    sigdelset(&mask, SIGINT);
    sigdelset(&mask, SIGTERM);
    ppoll(&pfd, 1, NULL, &mask);
}

/**
 * Writes all bytes to the host
 *
 * The critical section holds the tick, and with it every other task, while the host does not read: the driver of a
 * simulation would go on, and overrun the buffers of the monitors.
 *
 * @return the number of bytes, or -1 without a host. The reader closes the connection.
 */
int host_socket_tx_write(
    if_serial_t *iface,
    const void *buf,
    int bytes)
{
    host_socket_if_t *sock = (host_socket_if_t *) iface;
    const uint8_t *cur = buf;
    int remaining = bytes;
    ssize_t len;

    rtos_critical_enter();
    while (remaining > 0 && sock->tag == HOST_SOCKET_CONNECTED) {
        /* Without MSG_NOSIGNAL, a host that has disconnected would end the process with SIGPIPE */
        len = send(sock->u.connected.fd, cur, (size_t) remaining, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (len >= 0) {
            cur += len;
            remaining -= (int) len;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            host_socket_wait_writable(sock->u.connected.fd);
        } else if (errno != EINTR) {
            break;
        }
    }
    rtos_critical_exit();
    return (remaining == 0) ? bytes : -1;
}

void host_socket_tx_wait_done(
    if_serial_t *iface,
    rtos_tick_t timeout)
{
    /* The socket has the bytes, nothing to wait for */
}
