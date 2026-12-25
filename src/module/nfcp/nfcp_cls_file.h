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

#include "module/nfcp/nfcp.h"

extern const nfcp_cls_t nfcp_cls_file;

#define NFCP_CLS_FILE                       2
#define NFCP_CLS_FILE_OP_STAT               0
#define NFCP_CLS_FILE_OP_LIST               1
#define NFCP_CLS_FILE_OP_OPEN               2
#define NFCP_CLS_FILE_OP_READ               3
#define NFCP_CLS_FILE_OP_WRITE              4
#define NFCP_CLS_FILE_OP_CLOSE              5
#define NFCP_CLS_FILE_OP_RENAME             6
#define NFCP_CLS_FILE_OP_REMOVE             7
#define NFCP_CLS_FILE_OP_MKDIR              8
#define NFCP_CLS_FILE_OP_CHECKSUM           9
#define NFCP_CLS_FILE_OP_EXPORT             10
#define NFCP_CLS_FILE_NUM_OPS               11

/* Entry type */
#define NFCP_CLS_FILE_TYPE_NONE             0
#define NFCP_CLS_FILE_TYPE_FILE             1
#define NFCP_CLS_FILE_TYPE_DIR              2

/* Entry flags */
#define NFCP_CLS_FILE_FLAG_READ_ONLY        0x01
#define NFCP_CLS_FILE_FLAG_NAME_CUT         0x02

/* Mode of OPEN */
#define NFCP_CLS_FILE_MODE_READ             0
#define NFCP_CLS_FILE_MODE_WRITE            1

/* Flags of RENAME */
#define NFCP_CLS_FILE_RENAME_REPLACE        0x01

/* Longest path, in bytes */
#define NFCP_CLS_FILE_PATH_MAX              60

/* Most bytes one CHECKSUM covers */
#define NFCP_CLS_FILE_CHECKSUM_MAX          65536
