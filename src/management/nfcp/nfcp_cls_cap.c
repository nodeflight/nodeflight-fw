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

#include "management/nfcp/nfcp_cls_cap.h"
#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_cls_cap_pkt.h"
#include "integration/rtos.h"

#include "core/resource.h"
#include "core/peripheral.h"
#include "core/module.h"

static const char *nf_target = NF_TARGET;

static int nfcp_cls_cap_init(
    nfcp_t *nfcp,
    void *cls_storage);

static void nfcp_cls_cap_reset(
    nfcp_t *nfcp,
    void *cls_storage);

static nfcp_op_status_t nfcp_cls_cap_op_get_info(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_cap_op_get_resource(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_cap_op_get_peripheral(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

static nfcp_op_status_t nfcp_cls_cap_op_get_module(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length);

const static nfcp_operation_t nfcp_cls_cap_ops[NFCP_CLS_CAP_NUM_OPS] = {
    [NFCP_CLS_CAP_GET_INFO] =
        {
            .handler = nfcp_cls_cap_op_get_info,
            .handle_call = true,
        },
    [NFCP_CLS_CAP_GET_RS] =
        {
            .handler = nfcp_cls_cap_op_get_resource,
            .handle_call = true,
        },
    [NFCP_CLS_CAP_GET_PP] =
        {
            .handler = nfcp_cls_cap_op_get_peripheral,
            .handle_call = true,
        },
    [NFCP_CLS_CAP_GET_MD] =
        {
            .handler = nfcp_cls_cap_op_get_module,
            .handle_call = true,
        },
};

const nfcp_cls_t nfcp_cls_cap = {
    .cls_id = NFCP_CLS_CAP,
    .init = nfcp_cls_cap_init,
    .reset = nfcp_cls_cap_reset,
    .num_ops = NFCP_CLS_CAP_NUM_OPS,
    .ops = nfcp_cls_cap_ops,
};

static int nfcp_cls_cap_init(
    nfcp_t *nfcp,
    void *cls_storage)
{
    return 0;
}

static void nfcp_cls_cap_reset(
    nfcp_t *nfcp,
    void *cls_storage)
{
}

static uint8_t *prepare_response(
    nfcp_t *nfcp,
    const uint8_t *payload,
    int payload_len,
    uint8_t op,
    uint8_t seq_nr,
    uint16_t *obj_id,
    uint8_t *field_type,
    uint16_t *field_idx)
{
    nfcp_cls_cap_pkt_obj_ref_t ref;
    if (nfcp_cls_cap_pkt_obj_ref_unpack(&ref, payload, payload_len) < 0) {
        return NULL;
    }

    *obj_id = ref.obj_id;
    *field_type = ref.field_type;
    *field_idx = ref.field_idx;

    int resp_len = 0;
    if (0 == nfcp_tx_take(nfcp)) {
        /* Packet header */
        resp_len += nfcp_set_header(&nfcp->tx_buffer[resp_len], NFCP_CLS_CAP, op, true, true, seq_nr);

        /* Object header */
        resp_len += nfcp_cls_cap_pkt_obj_ref_pack(&nfcp->tx_buffer[resp_len], NFCP_PACKET_BUFFER_SIZE - resp_len, &ref);

        return &nfcp->tx_buffer[resp_len];
    } else {
        return NULL;
    }
}

/**
 * Returns the room left in the tx buffer from ptr
 */
static inline int cap_room(
    const nfcp_t *nfcp,
    const uint8_t *ptr)
{
    return NFCP_PACKET_BUFFER_SIZE - (int) (ptr - nfcp->tx_buffer);
}

/**
 * Returns the length of a text that follows a fixed part of fixed_len bytes at ptr, cut at the maximum packet length
 *
 * The packing of the response then always fits the tx buffer.
 */
static inline uint16_t cap_text_len(
    const nfcp_t *nfcp,
    const uint8_t *ptr,
    int fixed_len,
    const char *text)
{
    return nfcp_text_len(text, (uint16_t) (NFCP_MAX_PACKET_LENGTH - (int) (ptr - nfcp->tx_buffer) - fixed_len));
}

static void send_response(
    nfcp_t *nfcp,
    uint8_t *end_ptr)
{
    int length = end_ptr - nfcp->tx_buffer;

    nfcp_tx_packet(nfcp, nfcp->tx_buffer, length);
    nfcp_tx_give(nfcp);
}

static nfcp_op_status_t nfcp_cls_cap_op_get_info(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    int resp_len = 0;
    if (0 == nfcp_tx_take(nfcp)) {
        resp_len += nfcp_set_header(
            &nfcp->tx_buffer[resp_len], NFCP_CLS_CAP, NFCP_CLS_CAP_GET_INFO, true, true, seq_nr);

        resp_len += nfcp_cls_cap_pkt_info_resp_pack(
            &nfcp->tx_buffer[resp_len],
            NFCP_PACKET_BUFFER_SIZE - resp_len,
            &(const nfcp_cls_cap_pkt_info_resp_t) {
                .rs_count = rs_get_count(),
                .pp_count = pp_get_count(),
                .md_count = md_get_decl_count(),
                .cpu_mhz = rtos_cpu_clock_hz() / 1000000ul,
                .target = nf_target,
                .target_len = cap_text_len(nfcp, &nfcp->tx_buffer[resp_len], NFCP_CLS_CAP_PKT_INFO_RESP_LEN, nf_target),
            });

        nfcp_tx_packet(nfcp, nfcp->tx_buffer, resp_len);
        nfcp_tx_give(nfcp);
    }
    return NFCP_OP_STATUS_SUCCESS;
}

static nfcp_op_status_t nfcp_cls_cap_op_get_resource(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    uint16_t obj_id;
    uint8_t field_type;
    uint16_t field_idx;

    uint8_t *ptr = prepare_response(
        nfcp, payload, length, NFCP_CLS_CAP_GET_RS, seq_nr, &obj_id, &field_type, &field_idx);
    if (ptr == NULL) {
        /* TODO: Better error handling */
        return NFCP_OP_STATUS_SUCCESS;
    }

    rs_id_t rs;
    char name[RS_NAME_LEN];
    if (!rs_get_by_index(obj_id, &rs)) {
        /* TODO: Error handling */
    } else if (field_type == 0 && field_idx == 0) {
        /* Resource info */
        rs_get_name(rs, name);
        ptr += nfcp_cls_cap_pkt_rs_info_pack(
            ptr,
            cap_room(nfcp, ptr),
            &(const nfcp_cls_cap_pkt_rs_info_t) {
                .type = rs.kind,
                .count_avail = rs_get_count_avail(rs),
                .name = name,
                .name_len = cap_text_len(nfcp, ptr, NFCP_CLS_CAP_PKT_RS_INFO_LEN, name),
            });
    }
    send_response(nfcp, ptr);
    return NFCP_OP_STATUS_SUCCESS;
}

static nfcp_op_status_t nfcp_cls_cap_op_get_peripheral(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    uint16_t obj_id;
    uint8_t field_type;
    uint16_t field_idx;
    char name[RS_NAME_LEN];

    uint8_t *ptr = prepare_response(
        nfcp, payload, length, NFCP_CLS_CAP_GET_PP, seq_nr, &obj_id, &field_type, &field_idx);
    if (ptr == NULL) {
        /* TODO: Better error handling */
        return NFCP_OP_STATUS_SUCCESS;
    }

    const pp_inst_decl_t *pp = pp_get_by_index(obj_id);
    if (pp == NULL) {
        send_response(nfcp, ptr);
        return NFCP_OP_STATUS_SUCCESS;
    }

    if (field_type == 0 && field_idx == 0) {
        ptr += nfcp_cls_cap_pkt_pp_info_pack(
            ptr,
            cap_room(nfcp, ptr),
            &(const nfcp_cls_cap_pkt_pp_info_t) {
                .type = pp->decl->type,
                .num_rscs = pp->decl->num_rscs,
                .num_arg_opts = pp->num_rscs_opts,
                .tag = pp->tag,
                .tag_len = cap_text_len(nfcp, ptr, NFCP_CLS_CAP_PKT_PP_INFO_LEN, pp->tag),
            });
    } else if (field_type == 1 && field_idx < pp->num_rscs_opts) {
        rs_get_name(pp_get_rs_id(&pp->rscs[field_idx]), name);
        ptr += nfcp_cls_cap_pkt_pp_arg_pack(
            ptr,
            cap_room(nfcp, ptr),
            &(const nfcp_cls_cap_pkt_pp_arg_t) {
                .arg_nr = pp->rscs[field_idx].arg_nr,
                .name = name,
                .name_len = cap_text_len(nfcp, ptr, NFCP_CLS_CAP_PKT_PP_ARG_LEN, name),
            });
    }

    send_response(nfcp, ptr);
    return NFCP_OP_STATUS_SUCCESS;
}

static nfcp_op_status_t nfcp_cls_cap_op_get_module(
    nfcp_t *nfcp,
    void *cls_storage,
    bool is_call,
    uint8_t seq_nr,
    uint8_t *payload,
    int length)
{
    uint16_t obj_id;
    uint8_t field_type;
    uint16_t field_idx;

    uint8_t *ptr = prepare_response(
        nfcp, payload, length, NFCP_CLS_CAP_GET_MD, seq_nr, &obj_id, &field_type, &field_idx);
    if (ptr == NULL) {
        /* TODO: Better error handling */
        return NFCP_OP_STATUS_SUCCESS;
    }

    const md_decl_t *md = md_get_decl_by_id(obj_id);
    if (md == NULL) {
        send_response(nfcp, ptr);
        return NFCP_OP_STATUS_SUCCESS;
    }

    /* Count args */
    uint16_t num_args = 0;
    while (md->args[num_args].name != NULL) {
        num_args++;
    }

    /* Count outputs */
    uint16_t num_outputs = 0;
    while (md->outputs && md->outputs[num_outputs].type != LK_TYPE_NULL) {
        num_outputs++;
    }

    if (field_type == 0 && field_idx == 0) {
        /* Module info */
        ptr += nfcp_cls_cap_pkt_md_info_pack(
            ptr,
            cap_room(nfcp, ptr),
            &(const nfcp_cls_cap_pkt_md_info_t) {
                .num_args = num_args,
                .num_outputs = num_outputs,
                .name = md->name,
                .name_len = cap_text_len(nfcp, ptr, NFCP_CLS_CAP_PKT_MD_INFO_LEN, md->name),
            });
    } else if (field_type == 1 && field_idx < num_args) {
        const md_arg_decl_t *arg = &md->args[field_idx];
        ptr += nfcp_cls_cap_pkt_md_arg_pack(
            ptr,
            cap_room(nfcp, ptr),
            &(const nfcp_cls_cap_pkt_md_arg_t) {
                .mode = arg->mode,
                .type = arg->type,
                .subtype = arg->subtype,
                .name = arg->name,
                .name_len = cap_text_len(nfcp, ptr, NFCP_CLS_CAP_PKT_MD_ARG_LEN, arg->name),
            });
    } else if (field_type == 2 && field_idx < num_outputs) {
        const lk_named_type_t *output = &md->outputs[field_idx];
        ptr += nfcp_cls_cap_pkt_md_output_pack(
            ptr,
            cap_room(nfcp, ptr),
            &(const nfcp_cls_cap_pkt_md_output_t) {
                .type = output->type,
                .name = output->name,
                .name_len = cap_text_len(nfcp, ptr, NFCP_CLS_CAP_PKT_MD_OUTPUT_LEN, output->name),
            });
    }
    send_response(nfcp, ptr);
    return NFCP_OP_STATUS_SUCCESS;
}
