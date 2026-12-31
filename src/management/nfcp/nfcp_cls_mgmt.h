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

#include "management/nfcp/nfcp.h"

#include "core/log.h"

#include <stdbool.h>

extern const nfcp_cls_t nfcp_cls_mgmt;

#define NFCP_CLS_MGMT                      0
#define NFCP_CLS_MGMT_OP_SESSION_ID        0
#define NFCP_CLS_MGMT_OP_LOG_MESSAGE       1
#define NFCP_CLS_MGMT_OP_INVALID_CLASS     2
#define NFCP_CLS_MGMT_OP_INVALID_OPERATION 3
#define NFCP_CLS_MGMT_OP_RESET             4
#define NFCP_CLS_MGMT_OP_BOOTLOADER        5
#define NFCP_CLS_MGMT_NUM_OPS              6

/* Result of RESET and BOOTLOADER; only BOOTLOADER has UNSUPPORTED */
#define NFCP_CLS_MGMT_RESET_RESTART     0
#define NFCP_CLS_MGMT_RESET_NO_SESSION  1
#define NFCP_CLS_MGMT_RESET_BLOCKED     2
#define NFCP_CLS_MGMT_RESET_UNSUPPORTED 3

typedef struct nfcp_cls_mgmt_s {
    log_output_t output;
    uint32_t session_id;
} nfcp_cls_mgmt_t;

/**
 * Returns true while a session is open on nfcp
 */
bool nfcp_cls_mgmt_has_session(nfcp_t *nfcp);
