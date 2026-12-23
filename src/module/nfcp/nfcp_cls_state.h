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

extern const nfcp_cls_t nfcp_cls_state;

#define NFCP_CLS_STATE                      4
#define NFCP_CLS_STATE_OP_GET_IDENTITY      0
#define NFCP_CLS_STATE_OP_GET_LOAD          1
#define NFCP_CLS_STATE_OP_GET_HEALTH        2
#define NFCP_CLS_STATE_OP_GET_SCHEDULE      3
#define NFCP_CLS_STATE_OP_GET_CHIP_ID       4
#define NFCP_CLS_STATE_NUM_OPS              5
