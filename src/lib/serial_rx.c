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

#include <string.h>

/* The core is single, so the compiler is the only one that could reorder an access to buf and one to head or tail */
#define SERIAL_RX_BARRIER() __asm volatile("" ::: "memory")

/* Bytes that one step of a read copies: the interrupt handler gets their slots back after each step */
#define SERIAL_RX_BLOCK_MAX 64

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

/* Copies words: the memcpy() of the C library is built for size, and takes more than 10 cycles for each byte */
static void serial_rx_copy_block(
    uint8_t *dst,
    const uint8_t *src,
    uint16_t count)
{
    uint32_t word;

    for (; count >= sizeof(word); count -= sizeof(word)) {
        /* An access to an unaligned word, which the cores permit for a single load and store */
        __builtin_memcpy(&word, src, sizeof(word));
        __builtin_memcpy(dst, &word, sizeof(word));
        src += sizeof(word);
        dst += sizeof(word);
    }
    for (; count > 0; count--) {
        *dst++ = *src++;
    }
}

/* Returns how many of the count bytes to take: up to the first delimiter, which is part of them, or all */
static uint16_t serial_rx_until_delimiter(
    const uint8_t *bytes,
    uint16_t count,
    uint8_t delimiter)
{
    const uint8_t *found = memchr(bytes, delimiter, count);

    return (found == NULL) ? count : (uint16_t) (found - bytes + 1);
}

int serial_rx_copy(
    const serial_rx_mode_t *mode,
    const uint8_t *buf,
    uint16_t size,
    const volatile uint16_t *head,
    volatile uint16_t *tail,
    uint8_t *dst,
    int dst_size)
{
    uint16_t pos = *tail;
    int count = 0;
    bool ended = false;

    while (!ended && count < dst_size) {
        uint16_t end = *head;
        uint16_t block = ((end >= pos) ? end : size) - pos;

        if (block == 0) {
            break;
        }
        if (block > SERIAL_RX_BLOCK_MAX) {
            block = SERIAL_RX_BLOCK_MAX;
        }
        if (block > dst_size - count) {
            block = (uint16_t) (dst_size - count);
        }
        /* Loads the bytes after the check of head, and before the store of tail releases their slots */
        SERIAL_RX_BARRIER();
        if (mode->wake == SERIAL_RX_WAKE_DELIMITER) {
            block = serial_rx_until_delimiter(&buf[pos], block, mode->u.delimiter);
            ended = buf[pos + block - 1] == mode->u.delimiter;
        }
        serial_rx_copy_block(&dst[count], &buf[pos], block);
        SERIAL_RX_BARRIER();
        count += block;
        pos = (pos + block == size) ? 0 : pos + block;
        *tail = pos;
    }
    return count;
}

int serial_rx_get(
    serial_rx_t *rx,
    uint8_t *dst,
    int dst_size)
{
    return serial_rx_copy(&rx->mode, rx->buf, rx->size, &rx->head, &rx->tail, dst, dst_size);
}
