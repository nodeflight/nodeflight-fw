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

#pragma once

#include "core/interface_types.h"
#include "platform/native/host_socket_md.h"

#include <stdbool.h>
#include <stdint.h>

/* Bytes received ahead of a read */
#define HOST_SOCKET_RX_SIZE 256

typedef struct host_socket_if_s host_socket_if_t;

typedef enum {
    /* No socket: NODEFLIGHT_NFCP is not set */
    HOST_SOCKET_CLOSED,
    /* Waits for a host */
    HOST_SOCKET_LISTENING,
    HOST_SOCKET_CONNECTED,
} host_socket_tag_t;

/* Defined here, not in host_socket.c: the generated host_socket_md.c takes its size */
struct host_socket_if_s {
    if_serial_t header;
    /* Changed by the reader only, in critical sections, as the writers use the connection */
    host_socket_tag_t tag;
    union {
        /* HOST_SOCKET_LISTENING */
        struct {
            int listen_fd;
        } listening;
        /* HOST_SOCKET_CONNECTED */
        struct {
            int listen_fd;
            int fd;
            /* Received bytes from pos to len wait for a read */
            uint16_t pos;
            uint16_t len;
            uint8_t buffer[HOST_SOCKET_RX_SIZE];
        } connected;
    } u;
    /* -1 without a delimiter */
    int16_t delimiter;
};
