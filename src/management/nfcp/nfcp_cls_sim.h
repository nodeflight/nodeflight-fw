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

extern const nfcp_cls_t nfcp_cls_sim;

#define NFCP_CLS_SIM              6
#define NFCP_CLS_SIM_OP_GET_STATE 0
#define NFCP_CLS_SIM_OP_RUN_UNTIL 1
#define NFCP_CLS_SIM_OP_SET_INPUT 2
/* Sent by the device only, so a received one is an unknown operation */
#define NFCP_CLS_SIM_OP_REACHED        3
#define NFCP_CLS_SIM_OP_SET_INPUT_BOOL 4
#define NFCP_CLS_SIM_NUM_OPS           5

typedef enum {
    NFCP_CLS_SIM_IDLE,
    /* The host waits for REACHED */
    NFCP_CLS_SIM_WAITING,
} nfcp_cls_sim_tag_t;

/* Guarded by the transmission (nfcp_tx_take()), as the driver of the simulation sends REACHED */
typedef struct {
    nfcp_t *nfcp;
    nfcp_cls_sim_tag_t tag;
    union {
        /* NFCP_CLS_SIM_WAITING */
        struct {
            uint64_t until_us;
        } waiting;
    } u;
} nfcp_cls_sim_t;
