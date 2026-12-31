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
 * Receiver for CRSF, the serial protocol of Crossfire and ExpressLRS receivers
 *
 * Sources: [spec] is https://github.com/tbs-fpv/tbs-crsf-spec, crsf.md at a73f7dc; [elrs] is
 * https://github.com/ExpressLRS/ExpressLRS at ae3e588.
 *
 * A frame is the sync byte, a length, a type, the payload and a CRC-8. The length counts the bytes after itself. The
 * receiver has no frame for a lost link: ExpressLRS sends a channel frame per packet that it receives and none for a
 * missed one, and its link statistics continue every 100 ms without a link ([elrs] SerialCRSF::sendRCFrame(),
 * checkSendLinkStatsToFc()). Only channel frames therefore count for signal_loss and failsafe.
 */

#include "core/config.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "lib/crc.h"
#include "common/receiver/crsf_md.h"
#include "common/receiver/rc_channels.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/*
 * The default of ExpressLRS ([elrs] options.cpp, "rcvr-uart-baud"); [spec] "Dual-Wire Full-Duplex UART" has 416666,
 * 0.8 % less. The divider of the UART adds an error of at most 0.33 % on the F7 and 0.25 % on the F4
 */
#define CRSF_BAUDRATE 420000

/* [spec] "Structure" and "Frame Details": 64 bytes with sync and CRC, and lengths of 2 to 62 */
#define CRSF_FRAME_SIZE_MAX 64
#define CRSF_LENGTH_MIN     2
#define CRSF_LENGTH_MAX     62

/*
 * [spec] "Frame Details" also allows the address of a device as the first byte. Receivers send this one, the address of
 * a flight controller ([elrs] SerialCRSF.cpp), and a single value finds the start of a frame sooner
 */
#define CRSF_SYNC 0xc8

/* [spec] "0x14 Link Statistics" and "0x16 RC Channels Packed Payload", with the size of the payload of the former */
#define CRSF_TYPE_LINK_STATISTICS 0x14
#define CRSF_LINK_STATISTICS_SIZE 10
#define CRSF_TYPE_CHANNELS        0x16

/*
 * [spec] "0x32 Direct Commands" and "0x32.0x01 FC Commands". The payload is the destination, the origin, the command,
 * the subcommand and a CRC of its own, which starts at the type
 */
#define CRSF_TYPE_COMMAND            0x32
#define CRSF_COMMAND_SIZE            5
#define CRSF_COMMAND_CRC_POLY        0xba
#define CRSF_COMMAND_FC              0x01
#define CRSF_COMMAND_FC_FORCE_DISARM 0x01
/* [spec] "Device Addresses" */
#define CRSF_ADDRESS_FC 0xc8

/*
 * The longest time between channel frames without a loss is 80 ms: at 25 Hz, the slowest rate of ExpressLRS, with every
 * second to eighth packet used for telemetry ([elrs] common.cpp, RATE_LORA_900_25HZ)
 */
#define CRSF_LOSS_MS 100
/* [spec] "0x16 RC Channels Packed Payload" recommends 1 s before the failsafe */
#define CRSF_LOSSES_FAILSAFE (1000 / CRSF_LOSS_MS)

/* The outputs without link statistics: no packets, and the lowest values of the fields */
#define CRSF_NO_LINK_QUALITY 0.0f
#define CRSF_NO_RSSI_DBM     -255.0f
#define CRSF_NO_SNR          -128.0f

/*
 * 3 ms of a full line, while tasks of a higher priority run. The port wakes the task at the end of a frame, not per
 * byte
 */
#define CRSF_RX_BUFFER_SIZE 128
/* Nothing is sent, but the port needs a buffer to drive the pin, and refuses one of size 1 */
#define CRSF_TX_BUFFER_SIZE 2

typedef struct crsf_s crsf_t;

struct crsf_s {
    if_serial_handle_t if_ser;
    /* None without a schedule */
    sc_handle_t sched;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(CRSF) task_stack;

    /* Start of the present wait for a channel frame, and the waits of CRSF_LOSS_MS before it without one */
    rtos_tick_t wait_start;
    uint8_t losses;

    /* Set by the task, taken by the next run of the schedule */
    volatile bool force_disarm_received;

    /* Outputs */
    float channels[RC_CHANNELS_COUNT];
    float link_quality;
    float rssi_dbm;
    float snr;
    bool failsafe;
    bool signal_loss;
    /* Written by the schedule, the others by the task */
    bool force_disarm;
};

static void crsf_clear_link_statistics(
    crsf_t *crsf)
{
    crsf->link_quality = CRSF_NO_LINK_QUALITY;
    crsf->rssi_dbm = CRSF_NO_RSSI_DBM;
    crsf->snr = CRSF_NO_SNR;
}

static void crsf_set_losses(
    crsf_t *crsf,
    uint8_t losses)
{
    crsf->losses = losses;
    crsf->signal_loss = losses > 0;
    crsf->failsafe = losses >= CRSF_LOSSES_FAILSAFE;
    crsf->wait_start = rtos_tick_count();
    if (crsf->sched.index != 0) {
        sc_trigger_handle(crsf->sched);
    }
}

/**
 * Takes the values of the uplink, the direction to this receiver
 */
static void crsf_handle_link_statistics(
    crsf_t *crsf,
    const uint8_t *payload)
{
    /* RSSI of antenna 1 and 2 in -dBm, link quality, SNR, active antenna from 0 ([elrs] getRFlinkInfo()) */
    crsf->rssi_dbm = -(float) payload[payload[4] == 0 ? 0 : 1];
    crsf->link_quality = (float) payload[2];
    crsf->snr = (float) (int8_t) payload[3];
}

/**
 * @param frame the type and the payload
 * @param size size of the payload
 */
static void crsf_handle_command(
    crsf_t *crsf,
    const uint8_t *frame,
    uint8_t size)
{
    if (frame[1] != CRSF_ADDRESS_FC || frame[3] != CRSF_COMMAND_FC || frame[4] != CRSF_COMMAND_FC_FORCE_DISARM ||
        crc8(frame, size, 0, CRSF_COMMAND_CRC_POLY) != frame[size]) {
        return;
    }
    if (crsf->sched.index != 0) {
        crsf->force_disarm_received = true;
        /* Without a wait for the next channel frame */
        sc_trigger_handle(crsf->sched);
    }
}

/**
 * Handles a frame with a valid CRC. A payload may be longer than its type needs ([spec] "Frame Details")
 */
static void crsf_handle_frame(
    crsf_t *crsf,
    uint8_t type,
    const uint8_t *payload,
    uint8_t size)
{
    if (type == CRSF_TYPE_CHANNELS && size >= RC_CHANNELS_SIZE) {
        rc_channels_decode(crsf->channels, payload);
        crsf_set_losses(crsf, 0);
    } else if (type == CRSF_TYPE_LINK_STATISTICS && size >= CRSF_LINK_STATISTICS_SIZE) {
        crsf_handle_link_statistics(crsf, payload);
    } else if (type == CRSF_TYPE_COMMAND && size >= CRSF_COMMAND_SIZE) {
        crsf_handle_command(crsf, payload - 1, size);
    }
}

/**
 * Handles the complete frames of the received bytes, and moves the rest to the start of buf
 *
 * A byte that starts no valid frame is skipped alone: the sync byte also occurs within a frame, and the next frame may
 * start inside the bytes that a false one covers.
 *
 * @return the number of bytes left, less than CRSF_FRAME_SIZE_MAX
 */
static uint8_t crsf_handle_bytes(
    crsf_t *crsf,
    uint8_t *buf,
    uint8_t len)
{
    uint8_t pos = 0;

    while (len - pos >= 2) {
        const uint8_t *frame = &buf[pos];
        uint8_t length = frame[1];

        if (frame[0] != CRSF_SYNC || length < CRSF_LENGTH_MIN || length > CRSF_LENGTH_MAX) {
            pos++;
            continue;
        }
        if (len - pos < 2 + length) {
            break;
        }
        /* Over type and payload; the CRC is the last byte */
        if (crc8(&frame[2], length - 1, 0, CRC8_POLY_DVB_S2) != frame[1 + length]) {
            pos++;
            continue;
        }
        crsf_handle_frame(crsf, frame[2], &frame[3], length - 2);
        pos += 2 + length;
    }
    memmove(buf, &buf[pos], len - pos);
    return len - pos;
}

static void crsf_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

/*
 * The output is true for exactly one run, for the modules after this one. The task cannot do that: it does not know when
 * a run ends
 */
static void crsf_sched_run(
    void *storage)
{
    crsf_t *crsf = storage;

    crsf->force_disarm = crsf->force_disarm_received;
    if (crsf->force_disarm) {
        crsf->force_disarm_received = false;
    }
}

static void crsf_task(
    void *storage)
{
    crsf_t *crsf = storage;
    const rtos_tick_t loss_ticks = rtos_ms_to_ticks(CRSF_LOSS_MS);
    uint8_t buf[CRSF_FRAME_SIZE_MAX];
    uint8_t len = 0;
    rtos_tick_t waited;
    int res;

    crsf->wait_start = rtos_tick_count();
    for (;;) {
        waited = rtos_tick_count() - crsf->wait_start;
        res = if_serial_rx_read(
            crsf->if_ser, &buf[len], CRSF_FRAME_SIZE_MAX - len, (waited < loss_ticks) ? loss_ticks - waited : 0);
        if (res > 0) {
            len = crsf_handle_bytes(crsf, buf, len + (uint8_t) res);
        }
        /* After the read: a frame that waited in the buffer of the port is no loss */
        if (rtos_tick_count() - crsf->wait_start >= loss_ticks) {
            if (crsf->losses == CRSF_LOSSES_FAILSAFE - 1) {
                crsf_clear_link_statistics(crsf);
            }
            crsf_set_losses(crsf, (crsf->losses < CRSF_LOSSES_FAILSAFE) ? crsf->losses + 1 : CRSF_LOSSES_FAILSAFE);
        }
    }
}

MD_STORAGE(crsf, crsf_t);

int crsf_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    int32_t frequency = args[CRSF_ARG_FREQUENCY].const_int;
    sc_t *sched = args[CRSF_ARG_SCHEDULE].sched;
    crsf_t *crsf = storage;
    float *ch;

    if (frequency < 1) {
        cf_error("Frequency %ld, need >=1", (long) frequency);
        return -1;
    }

    crsf->if_ser = IF_SERIAL(args[CRSF_ARG_SERIAL].iface);
    crsf->sched = sc_get_handle(sched);
    crsf->losses = CRSF_LOSSES_FAILSAFE;
    crsf->failsafe = true;
    crsf->signal_loss = true;
    crsf_clear_link_statistics(crsf);

    if (sched != NULL && sc_configure_source(sched, 1.0f / (float) frequency) != 0) {
        return -1;
    }

    if (if_serial_configure(
            crsf->if_ser,
            &(const if_serial_cf_t) {
                .baudrate = CRSF_BAUDRATE,
                .tx_buf_size = CRSF_TX_BUFFER_SIZE,
                .rx_buf_size = CRSF_RX_BUFFER_SIZE,
                .flags = IF_SERIAL_WAKE_ON_IDLE,
                .storage = crsf,
            }) != 0) {
        cf_error("Cannot configure serial port");
        return -1;
    }

    ch = crsf->channels;
    if (lk_register(
            md,
            name,
            &ch[0],
            &ch[1],
            &ch[2],
            &ch[3],
            &ch[4],
            &ch[5],
            &ch[6],
            &ch[7],
            &ch[8],
            &ch[9],
            &ch[10],
            &ch[11],
            &ch[12],
            &ch[13],
            &ch[14],
            &ch[15],
            &crsf->link_quality,
            &crsf->rssi_dbm,
            &crsf->snr,
            &crsf->failsafe,
            &crsf->signal_loss,
            &crsf->force_disarm) < 0) {
        return -1;
    }

    if (crsf->sched.index != 0) {
        if (sc_register_client(sched, crsf_sched_init, crsf_sched_run, crsf) < 0) {
            return -1;
        }
    }

    return RTOS_TASK_MODULE(CRSF, name, &crsf->task, &crsf->task_stack, crsf_task, crsf);
}
