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

#include "lib/serial_rx.h"

/* The core is single, so the compiler is the only one that could reorder an access to buf and one to head or tail */
#define SERIAL_RX_BARRIER() __asm volatile("" ::: "memory")

void serial_rx_init(
    serial_rx_t *rx,
    const serial_rx_mode_t *mode,
    uint8_t *buf,
    uint16_t size)
{
    rx->mode = *mode;
    rx->buf = buf;
    rx->size = size;
    rx->head = 0;
    rx->tail = 0;
    rx->dropped = 0;
}

bool serial_rx_put(
    serial_rx_t *rx,
    uint8_t byte)
{
    uint16_t head = rx->head;
    uint16_t tail = rx->tail;
    uint16_t next = (head + 1 == rx->size) ? 0 : head + 1;
    uint16_t used;

    if (next != tail) {
        rx->buf[head] = byte;
        SERIAL_RX_BARRIER();
        rx->head = next;
        head = next;
    } else {
        rx->dropped++;
    }

    used = (head >= tail) ? head - tail : head + rx->size - tail;
    if (rx->size - used < rx->size / 4) {
        return true;
    }
    switch (rx->mode.wake) {
    case SERIAL_RX_WAKE_BYTE:
        return true;
    case SERIAL_RX_WAKE_DELIMITER:
        return byte == rx->mode.u.delimiter;
    case SERIAL_RX_WAKE_IDLE:
        return false;
    }
    return true;
}

int serial_rx_get(
    serial_rx_t *rx,
    uint8_t *dst,
    int dst_size)
{
    uint16_t tail = rx->tail;
    int count = 0;

    while (tail != rx->head && count < dst_size) {
        uint8_t byte;

        /* Loads the byte after the check of head, and before the store of tail releases the slot */
        SERIAL_RX_BARRIER();
        byte = rx->buf[tail];
        SERIAL_RX_BARRIER();
        tail = (tail + 1 == rx->size) ? 0 : tail + 1;
        /* Stored at each byte, so the interrupt handler sees the space at once */
        rx->tail = tail;
        dst[count++] = byte;
        if (rx->mode.wake == SERIAL_RX_WAKE_DELIMITER && byte == rx->mode.u.delimiter) {
            break;
        }
    }
    return count;
}
