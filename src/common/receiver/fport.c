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

#include "core/module.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/config.h"
#include "core/scheduler.h"
#include "core/link.h"
#include "lib/hdlc.h"
#include "integration/rtos.h"

#include "core/log.h"
#include "common/receiver/fport_md.h"
#include "common/receiver/rc_channels.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define DEBUG_ERRORS 0

#if DEBUG_ERRORS
#define D_ERROR_PRINTLN(...) log_println(__VA_ARGS__);
#else
#define D_ERROR_PRINTLN(...) \
    do {                     \
    } while (0)
#endif

#define FPORT_FLAG_FAILSAFE   0x08
#define FPORT_FLAG_FRAME_LOST 0x04
#define FPORT_FLAG_CH18       0x02
#define FPORT_FLAG_CH17       0x01

/* The longest time between control frames without a loss */
#define FPORT_TIMEOUT_MS 50

/**
 * Buffer size packet processing
 *
 * It will be stored unstuffed in this buffer. Worst case is therefore double the size
 */
#define FPORT_RX_MAX_PACKET_SIZE 64
/**
 * Buffer size for uart rx queue
 * Note that this should handle padding, and reception of next packet prior to previous being processed
 *
 * Can be less than packet size, at the expense of more task switches
 */
#define FPORT_RX_BUFFER_SIZE 64
/**
 * Buffer size for uart tx queue
 * Should handle telemetry response, nothing more reall
 */
#define FPORT_TX_BUFFER_SIZE 32

typedef struct fport_s fport_t;

struct fport_s {
    if_serial_handle_t if_ser;
    /* None without a schedule */
    sc_handle_t target_scheduler;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(FPORT) task_stack;

    /* Outputs */
    float f_chn[RC_CHANNELS_COUNT];
    bool ch17;
    bool ch18;
    float f_rssi;
    bool failsafe;
    bool signal_loss;
};

static void fport_task(void *storage);

MD_STORAGE(fport, fport_t);

int fport_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    fport_t *fport_if = storage;
    sc_t *sched = args[FPORT_ARG_SCHEDULE].sched;
    int status;

    fport_if->if_ser = IF_SERIAL(args[FPORT_ARG_SERIAL].iface);
    fport_if->target_scheduler = sc_get_handle(sched);

    fport_if->failsafe = true;
    fport_if->signal_loss = true;

    if (sched != NULL) {
        if (0 != sc_configure_source(sched, 1.0f / FPORT_RATE_SCHEDULE)) {
            return -1;
        }
    }

    if (if_serial_configure(
            fport_if->if_ser,
            &(const if_serial_cf_t) {
                .baudrate = 115200,
                .tx_buf_size = FPORT_TX_BUFFER_SIZE,
                .rx_buf_size = FPORT_RX_BUFFER_SIZE,
                .flags =
                    (IF_SERIAL_HALF_DUPLEX | IF_SERIAL_INVERTED_RX | IF_SERIAL_INVERTED_TX |
                     IF_SERIAL_HAS_FRAME_DELIMITER),
                .frame_delimiter = HDLC_FRAME_BOUNDARY,
                .storage = fport_if,
            }) != 0) {
        cf_error("Cannot configure serial port");
        return -1;
    }

    status = lk_register(
        md,
        name,
        &fport_if->f_chn[0],
        &fport_if->f_chn[1],
        &fport_if->f_chn[2],
        &fport_if->f_chn[3],
        &fport_if->f_chn[4],
        &fport_if->f_chn[5],
        &fport_if->f_chn[6],
        &fport_if->f_chn[7],
        &fport_if->f_chn[8],
        &fport_if->f_chn[9],
        &fport_if->f_chn[10],
        &fport_if->f_chn[11],
        &fport_if->f_chn[12],
        &fport_if->f_chn[13],
        &fport_if->f_chn[14],
        &fport_if->f_chn[15],
        &fport_if->ch17,
        &fport_if->ch18,
        &fport_if->f_rssi,
        &fport_if->failsafe,
        &fport_if->signal_loss);
    if (status < 0) {
        return -1;
    }

    return RTOS_TASK_MODULE(FPORT, name, &fport_if->task, &fport_if->task_stack, fport_task, fport_if);
}

/**
 * Handles the bytes up to a frame boundary, and drops an empty or damaged frame
 *
 * @return true for a control frame, the only one with channels
 */
static bool fport_handle_frame(
    fport_t *fport_if,
    uint8_t *buf,
    int len)
{
    uint16_t checksum = 0;
    int i;

    len = hdlc_frame_unstuff(buf, len);

    /* Ignore error frames and empty frames */
    if (len <= 0) {
        return false;
    }

    /* Validate buf length against length header */
    if (len != buf[0] + 2) {
        D_ERROR_PRINTLN("Invalid length %d %u", len, buf[0]);
        return false;
    }

    for (i = 0; i < len; i++) {
        checksum += buf[i];
    }
    while (checksum > 0xff) {
        checksum = (checksum & 0xff) + (checksum >> 8);
    }
    if (checksum != 0xff) {
        D_ERROR_PRINTLN("Invalid checksum %u", checksum);
        return false;
    }

    /* TODO: add telemetry, the answer to a frame with buf[0] == 0x01 */
    if (buf[1] != 0x00 || len != 27) {
        return false;
    }
    rc_channels_decode(fport_if->f_chn, &buf[2]);
    fport_if->ch17 = (buf[24] & FPORT_FLAG_CH17) != 0;
    fport_if->ch18 = (buf[24] & FPORT_FLAG_CH18) != 0;
    fport_if->f_rssi = (float) buf[25];
    fport_if->failsafe = (buf[24] & FPORT_FLAG_FAILSAFE) != 0;
    fport_if->signal_loss = (buf[24] & FPORT_FLAG_FRAME_LOST) != 0;
    return true;
}

static void fport_task(
    void *storage)
{
    fport_t *fport_if = storage;
    const rtos_tick_t timeout_ticks = rtos_ms_to_ticks(FPORT_TIMEOUT_MS);
    /* Start of the present wait for a control frame */
    rtos_tick_t wait_start = rtos_tick_count();
    uint8_t buf[FPORT_RX_MAX_PACKET_SIZE];
    rtos_tick_t waited;
    bool update;
    int len = 0;
    int res;

    for (;;) {
        waited = rtos_tick_count() - wait_start;
        res = if_serial_rx_read(
            fport_if->if_ser,
            &buf[len],
            FPORT_RX_MAX_PACKET_SIZE - len,
            (waited < timeout_ticks) ? timeout_ticks - waited : 0);
        update = false;
        /* TODO: error handling for a negative result */
        if (res > 0) {
            len += res;
            /* A read ends at a frame boundary, which keeps the sync */
            if (buf[len - 1] == HDLC_FRAME_BOUNDARY) {
                update = fport_handle_frame(fport_if, buf, len);
                len = 0;
            } else if (len == FPORT_RX_MAX_PACKET_SIZE) {
                /* Too long for a frame: the rest of it gets a bad checksum */
                len = 0;
            }
        }
        /*
         * After the read: a frame that waited in the buffer of the port is no loss. Damaged frames and frames without
         * channels do not end the wait
         */
        if (!update && rtos_tick_count() - wait_start >= timeout_ticks) {
            fport_if->failsafe = true;
            fport_if->signal_loss = true;
            D_ERROR_PRINTLN("timeout");
            update = true;
        }
        if (update) {
            wait_start = rtos_tick_count();
            if (fport_if->target_scheduler.index != 0) {
                sc_trigger_handle(fport_if->target_scheduler);
            }
        }
    }
}
