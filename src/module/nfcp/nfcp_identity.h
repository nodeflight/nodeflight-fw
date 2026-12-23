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

#include "module/nfcp/nfcp_pkt.h"

/* The identity block of docs/nfcp-specification.md section 8.5, in SESSION_ID and STATE GET_IDENTITY */
#define NFCP_IDENTITY_BUILD_ID_SIZE  20
#define NFCP_IDENTITY_COMMIT_SIZE    20
#define NFCP_IDENTITY_DIGEST_SIZE    32
#define NFCP_IDENTITY_LEN            (NFCP_PKT_IDENTITY_LEN + NFCP_IDENTITY_BUILD_ID_SIZE \
                                      + NFCP_IDENTITY_COMMIT_SIZE + 2 * NFCP_IDENTITY_DIGEST_SIZE)

/* Flags of the identity block */
#define NFCP_IDENTITY_FLAG_COMMIT       0x01 /* The commit field holds the commit */
#define NFCP_IDENTITY_FLAG_DIRTY        0x02 /* The work tree of the build differed from the commit */
#define NFCP_IDENTITY_FLAG_PARAM_DIGEST 0x04 /* The parameter digest field holds the digest */

/**
 * Writes the identity block of the device, from core/identity.h
 *
 * @return NFCP_IDENTITY_LEN
 */
int nfcp_identity_pack(
    uint8_t *dst);
