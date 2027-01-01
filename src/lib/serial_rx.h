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
 * Receive buffer of a serial port: a ring between the interrupt handler, which puts each byte, and one reading task.
 * Decides when the reader is worth a wake-up, so a frame does not cost a task switch per byte.
 *
 * One side puts and one side gets, on a single core. One slot of the ring stays free, so head == tail means empty only.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum serial_rx_wake_e {
    /* At each byte */
    SERIAL_RX_WAKE_BYTE = 0,
    /* At each delimiter, which also ends a read */
    SERIAL_RX_WAKE_DELIMITER,
    /* By the driver, at a pause on the line */
    SERIAL_RX_WAKE_IDLE
} serial_rx_wake_t;

/* When the reader wakes up; the member of u in use follows from wake, only SERIAL_RX_WAKE_DELIMITER has one */
typedef struct serial_rx_mode_s {
    serial_rx_wake_t wake;
    union {
        uint8_t delimiter;
    } u;
} serial_rx_mode_t;

typedef struct serial_rx_s {
    serial_rx_mode_t mode;
    uint8_t *buf;
    uint16_t size;
    volatile uint16_t head;
    volatile uint16_t tail;
} serial_rx_t;

/**
 * Sets the mode and empties the ring
 *
 * @param buf size bytes, at least 2
 */
void serial_rx_init(
    serial_rx_t *rx,
    const serial_rx_mode_t *mode,
    uint8_t *buf,
    uint16_t size);

/**
 * Adds a received byte. A full ring keeps the older bytes and drops this one
 *
 * @return true if the reader is to wake up: by the mode, or in every mode with less than a quarter of the ring free
 */
bool serial_rx_put(
    serial_rx_t *rx,
    uint8_t byte);

static inline bool serial_rx_is_empty(
    const serial_rx_t *rx)
{
    return rx->head == rx->tail;
}

/** Returns true if serial_rx_put() would drop the byte */
static inline bool serial_rx_is_full(
    const serial_rx_t *rx)
{
    return ((rx->head + 1 == rx->size) ? 0 : rx->head + 1) == rx->tail;
}

/**
 * Reads from a ring as serial_rx_get(), for a driver that keeps the ring in its own fields
 *
 * @param size of buf, at least 2
 * @param head the next slot that the interrupt handler fills, below size
 * @param tail the oldest byte, or head for an empty ring; moves on by the bytes taken
 */
int serial_rx_copy(
    const serial_rx_mode_t *mode,
    const uint8_t *buf,
    uint16_t size,
    const volatile uint16_t *head,
    volatile uint16_t *tail,
    uint8_t *dst,
    int dst_size);

/**
 * Takes the oldest bytes, at most dst_size, and with SERIAL_RX_WAKE_DELIMITER none after a delimiter
 *
 * @return number of bytes, 0 for an empty ring
 */
int serial_rx_get(
    serial_rx_t *rx,
    uint8_t *dst,
    int dst_size);
