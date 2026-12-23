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

#include <stdint.h>

/* Bytes of a digest */
#define SHA256_SIZE 32

/**
 * State of a SHA-256 computation (FIPS 180-4)
 *
 * The length counts bytes in 32 bits, so a message is limited to 4 GiB - 1 bytes. The block comes first, so that
 * sha256_final() can write the digest over it.
 */
typedef struct {
    uint8_t block[64];
    uint32_t h[8];
    uint32_t len;
} sha256_t;

/**
 * Starts a computation
 */
void sha256_init(
    sha256_t *ctx);

/**
 * Adds len bytes of data to the message
 */
void sha256_update(
    sha256_t *ctx,
    const void *data,
    uint32_t len);

/**
 * Pads the message and writes its digest
 *
 * The state is spent afterwards; sha256_init() starts a new computation. The digest may be written at the address of
 * ctx, over the block, which is not read after its last compression.
 */
void sha256_final(
    sha256_t *ctx,
    uint8_t digest[SHA256_SIZE]);
