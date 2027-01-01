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
#include "core/disk_access.h"
#include "lib/crc.h"
#include "integration/rtos.h"

#include "core/log.h"
#include "common/sdcard/sdcard_md.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
/*
 * At most 400 kHz until the card is initialized (SanDisk SD Card Product Manual v2.2, 3.4.6 Table 3-7: fOD). A bus that
 * cannot go as low may run 5 % faster, which cards tolerate in practice
 */
#define SDCARD_SPI_STARTUP_BAUD_RATE           400000UL
#define SDCARD_SPI_STARTUP_TOLERATED_BAUD_RATE 422000UL
#define SDCARD_SPI_RUNNING_BAUD_RATE           20000000UL

/*
 * Timeouts of the SanDisk microSD OEM Product Manual 2.0, 2.1.2 Table 3: ACMD41 to ready after power-up 1 s, block
 * read 100 ms, block write 250 ms; SDXC allows 500 ms for a write (SD Physical Layer Specification 3.00, 4.6.2).
 * The initialization tries again until its budget ends, for a card that starts slowly at power-up.
 */
#define SDCARD_INIT_BUDGET_MS 1000

/*
 * A failed initialization takes its whole budget, and FatFs initializes the disk again at each access while it is not
 * ready: without a card, every access would wait SDCARD_INIT_BUDGET_MS. Within this time after a failure, an
 * initialization fails at once, so at most a fifth of the time goes to initializations without a card, and an
 * inserted card is found at the first access after it
 */
#define SDCARD_INIT_RETRY_MS    4000
#define SDCARD_READ_TIMEOUT_MS  100
#define SDCARD_WRITE_TIMEOUT_MS 500

/*
 * Further tries of a read job after a failed block. Some cards answer single reads long after the timeout; until the
 * end of such a read, the card rejects all commands but an initialization. The limit keeps a job of a card that does
 * not recover below (SDCARD_READ_RETRIES + 1) * SDCARD_READ_TIMEOUT_MS + SDCARD_READ_RETRIES * SDCARD_INIT_BUDGET_MS,
 * apart from the status requests
 */
#define SDCARD_READ_RETRIES 2

/* R1 follows a command within NCR, at most 8 bytes (SanDisk SD Card Product Manual v2.2, 5.24 Table 5-5) */
#define SDCARD_NCR_MAX_BYTES 8

#define SDCARD_REQUEST_QUEUE_LENGTH 4

/* Notification of the calling task at the end of a job: bit 24, and bit 25 for a failed job */
#define SDCARD_NOTIFY_MASK   0xff000000UL
#define SDCARD_NOTIFY_DONE   0x01000000UL
#define SDCARD_NOTIFY_FAILED 0x02000000UL

/* The only block length of SD card writes (SanDisk SD Card Product Manual v2.2, 5.1) */
#define SDCARD_BLOCK_SIZE 512

/*
 * A reset of the MCU during a transfer leaves the card in it. After CMD17, the card sends the rest of the block and
 * answers no command until its end (5.4). Deselected, the card releases DO and its transfer waits (5.23.2), so the
 * remainder is clocked out selected: start token, block and CRC. A card that waits for the data of a write takes
 * these bytes as the block and rejects it for its CRC.
 */
#define SDCARD_DRAIN_BYTES (1 + SDCARD_BLOCK_SIZE + 2)

/* CMD0 tries after the drain: the first R1 may still be a byte of the transfer */
#define SDCARD_GO_IDLE_TRIES 4

/* Command indexes (SanDisk SD Card Product Manual v2.2, 5.17) */
#define SDCARD_CMD_GO_IDLE_STATE        0
#define SDCARD_CMD_SEND_IF_COND         8
#define SDCARD_CMD_SEND_CSD             9
#define SDCARD_CMD_SEND_CID             10
#define SDCARD_CMD_STOP_TRANSMISSION    12
#define SDCARD_CMD_SEND_STATUS          13
#define SDCARD_CMD_SET_BLOCKLEN         16
#define SDCARD_CMD_READ_SINGLE_BLOCK    17
#define SDCARD_CMD_WRITE_BLOCK          24
#define SDCARD_CMD_WRITE_MULTIPLE_BLOCK 25
#define SDCARD_CMD_APP_CMD              55
#define SDCARD_CMD_READ_OCR             58
#define SDCARD_ACMD_SD_SEND_OP_COND     41

/* R1 bits (5.18.1) */
#define SDCARD_R1_IDLE_STATE      0x01
#define SDCARD_R1_ILLEGAL_COMMAND 0x04

/* Data tokens (5.19) */
#define SDCARD_TOKEN_START_BLOCK       0xfe
#define SDCARD_TOKEN_START_BLOCK_MULTI 0xfc
#define SDCARD_TOKEN_STOP_TRAN         0xfd

/* Data response token xxx0sss1, sss = 010 for data accepted (5.18.6) */
#define SDCARD_DATA_RESPONSE_MASK     0x1f
#define SDCARD_DATA_RESPONSE_ACCEPTED 0x05

/*
 * CMD8 argument: 2.7-3.6 V and the check pattern 0xaa, echoed in R7. Bit 30 of the OCR: HCS in the ACMD41
 * argument, CCS in the response to CMD58 (SD Physical Layer Specification 3.00, 4.3 and 5.1)
 */
#define SDCARD_IF_COND 0x000001aaUL
#define SDCARD_OCR_CCS 0x40000000UL

#define DEBUG_COMMANDS 0
#define DEBUG_CALLS    0
#define DEBUG_ERRORS   0

#if DEBUG_COMMANDS
#define D_COMMAND_PRINTLN(...) log_println(__VA_ARGS__);
#else
#define D_COMMAND_PRINTLN(...) \
    do {                       \
    } while (0)
#endif

#if DEBUG_CALLS
#define D_CALL_PRINTLN(...) log_println(__VA_ARGS__);
#else
#define D_CALL_PRINTLN(...) \
    do {                    \
    } while (0)
#endif

#if DEBUG_ERRORS
#define D_ERROR_PRINTLN(...) log_println(__VA_ARGS__);
#else
#define D_ERROR_PRINTLN(...) \
    do {                     \
    } while (0)
#endif

typedef struct sdcard_s sdcard_t;
typedef struct sdcard_job_s sdcard_job_t;

typedef enum sdcard_job_id_s {
    SDCARD_JOB_ID_INITIALIZE,
    SDCARD_JOB_ID_STATUS,
    SDCARD_JOB_ID_READ,
    SDCARD_JOB_ID_WRITE,
    SDCARD_JOB_ID_SYNC,
    SDCARD_JOB_ID_SECTOR_COUNT
} sdcard_job_id_t;

/*
 * Card of the last initialization. CCS in the OCR selects the address unit of the data commands: bytes on a
 * standard capacity card, blocks on SDHC and SDXC (SD Physical Layer Specification 3.00, 4.3)
 */
typedef enum sdcard_type_s {
    /* No card known, at start and after a card stopped answering: the next initialization runs at once */
    SDCARD_TYPE_NONE = 0,
    /* The last initialization failed: the next one runs SDCARD_INIT_RETRY_MS after it */
    SDCARD_TYPE_FAILED,
    SDCARD_TYPE_BYTE_ADDRESS,
    SDCARD_TYPE_BLOCK_ADDRESS
} sdcard_type_t;

/* Registers of an initialized card; the CID holds the serial number, which tells two cards of a kind apart */
typedef struct sdcard_card_s {
    uint8_t csd[16];
    uint8_t cid[16];
} sdcard_card_t;

struct sdcard_job_s {
    rtos_task_t *calling_task;
    sdcard_job_id_t job_id;

    union {
        struct {
            uint8_t *buff;
            uint32_t sector;
            uint32_t count;
        } read;
        struct {
            const uint8_t *buff;
            uint32_t sector;
            uint32_t count;
        } write;
        uint32_t *sector_count;
    } arg;
};

struct sdcard_s {
    if_spi_handle_t if_spi;
    if_gpio_handle_t if_cs;

    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(SDCARD) task_stack;
    rtos_queue_t jobs;

    /* Written by the task of the card only */
    sdcard_type_t type;
    union {
        /* SDCARD_TYPE_FAILED: tick of the end of the failed initialization */
        rtos_tick_t failed;
        /* SDCARD_TYPE_BYTE_ADDRESS, SDCARD_TYPE_BLOCK_ADDRESS */
        sdcard_card_t card;
    } u;
};

static int sdcard_spi_configure_startup(sdcard_t *sdc);

static int sdcard_spi_configure_running(sdcard_t *sdc);

static uint8_t sdcard_crc7(
    const uint8_t *ptr,
    int len);

static rtos_tick_t sdcard_deadline(uint32_t ms);

static bool sdcard_expired(rtos_tick_t deadline);

static uint8_t sdcard_wait_token(
    sdcard_t *sdc,
    rtos_tick_t deadline);

static int sdcard_wait_ready(
    sdcard_t *sdc,
    rtos_tick_t deadline);

static int sdcard_send_command(
    sdcard_t *sdc,
    uint8_t command,
    uint32_t arg,
    rtos_tick_t deadline);

static uint8_t sdcard_read_r1(sdcard_t *sdc);

static uint8_t sdcard_command(
    sdcard_t *sdc,
    uint8_t command,
    uint32_t arg,
    rtos_tick_t deadline);

static int sdcard_read_u32(
    sdcard_t *sdc,
    uint32_t *value);

static int sdcard_read_block(
    sdcard_t *sdc,
    uint8_t command,
    uint32_t arg,
    uint8_t *dst,
    int size,
    rtos_tick_t deadline);

static int sdcard_write_data(
    sdcard_t *sdc,
    uint8_t token,
    const uint8_t *src);

static uint32_t sdcard_address(
    const sdcard_t *sdc,
    uint32_t sector);

static int sdcard_write_blocks(
    sdcard_t *sdc,
    const uint8_t *buff,
    uint32_t sector,
    uint32_t count);

static uint32_t sdcard_csd_bits(
    const uint8_t *csd,
    uint8_t msb,
    uint8_t width);

static int sdcard_sync(sdcard_t *sdc);

static uint32_t sdcard_get_sector_count(const sdcard_t *sdc);

static int sdcard_init_card(
    sdcard_t *sdc,
    rtos_tick_t deadline,
    sdcard_type_t *type,
    sdcard_card_t *card);

static uint8_t sdcard_initialize(sdcard_t *sdc);

static bool sdcard_check_card(sdcard_t *sdc);

static bool sdcard_recover(sdcard_t *sdc);

static int sdcard_read_blocks(
    sdcard_t *sdc,
    uint8_t *buff,
    uint32_t sector,
    uint32_t count);

static void sdcard_task(void *storage);

static int sdcard_disk_initialize(void *storage);

static bool sdcard_disk_is_ready(void *storage);

static int sdcard_disk_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count);

static int sdcard_disk_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count);

static int sdcard_disk_sync(void *storage);

static int sdcard_disk_get_sector_count(
    void *storage,
    uint32_t *count);

static const disk_driver_t sdcard_driver = {
    .read_only = false,
    .initialize = sdcard_disk_initialize,
    .is_ready = sdcard_disk_is_ready,
    .read = sdcard_disk_read,
    .write = sdcard_disk_write,
    .sync = sdcard_disk_sync,
    .get_sector_count = sdcard_disk_get_sector_count,
};

MD_STORAGE(sdcard, sdcard_t);

int sdcard_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    if (name == NULL) {
        /* SD card needs a name/mount point */
        return -1;
    }

    sdcard_t *sdc = storage;

    sdc->type = SDCARD_TYPE_NONE;

    sdc->if_spi = IF_SPI(args[SDCARD_ARG_SPI].iface);
    sdc->if_cs = IF_GPIO(args[SDCARD_ARG_CS].iface);
    if (sdcard_spi_configure_startup(sdc) != 0) {
        return -1;
    }

    if (rtos_queue_init(&sdc->jobs, SDCARD_REQUEST_QUEUE_LENGTH, sizeof(sdcard_job_t)) < 0) {
        return -1;
    }

    /* Before the disk is known: a task that reads the disk waits for this one */
    if (RTOS_TASK_MODULE(SDCARD, name, &sdc->task, &sdc->task_stack, sdcard_task, sdc) < 0) {
        return -1;
    }
    return disk_access_register(&sdcard_driver, name, sdc);
}

int sdcard_spi_configure_startup(
    sdcard_t *sdc)
{
    uint32_t max_baud_rate = SDCARD_SPI_STARTUP_BAUD_RATE;

    if (if_spi_get_min_baud_rate(sdc->if_spi) > SDCARD_SPI_STARTUP_BAUD_RATE) {
        max_baud_rate = SDCARD_SPI_STARTUP_TOLERATED_BAUD_RATE;
    }
    return if_spi_configure(
        sdc->if_spi,
        &(if_spi_cf_t) {
            .max_baud_rate = max_baud_rate,
            .mode = SPI_MODE_LEADING_LOW,
            .cs = sdc->if_cs,
        });
}

int sdcard_spi_configure_running(
    sdcard_t *sdc)
{
    return if_spi_configure(
        sdc->if_spi,
        &(if_spi_cf_t) {
            .max_baud_rate = SDCARD_SPI_RUNNING_BAUD_RATE,
            .mode = SPI_MODE_LEADING_LOW,
            .cs = sdc->if_cs,
        });
}

uint8_t sdcard_crc7(
    const uint8_t *ptr,
    int len)
{
    uint16_t crc = 0;
    int i;
    int bit;
    for (i = 0; i < len; i++) {
        crc ^= ptr[i];
        for (bit = 0; bit < 8; bit++) {
            if (crc & 0x80) {
                crc ^= 0x89;
            }
            crc <<= 1;
        }
    }
    /* crc7 seems to always be stored in msb 7bits with 1 at lsb */
    return crc | 1;
}

rtos_tick_t sdcard_deadline(
    uint32_t ms)
{
    /* One tick more: the current tick is partly over */
    return rtos_tick_count() + rtos_ms_to_ticks(ms) + 1;
}

bool sdcard_expired(
    rtos_tick_t deadline)
{
    /* The unsigned difference wraps: past the deadline it lies in the lower half of the range */
    return (rtos_tick_t) (rtos_tick_count() - deadline) <= ((rtos_tick_t) -1) / 2;
}

uint8_t sdcard_wait_token(
    sdcard_t *sdc,
    rtos_tick_t deadline)
{
    uint8_t rx;
    do {
        if (if_spi_transfer(sdc->if_spi, NULL, &rx, 1, SPI_CS_KEEP) != 0) {
            return 0xff;
        }
    } while (rx == 0xff && !sdcard_expired(deadline));
    return rx;
}

int sdcard_wait_ready(
    sdcard_t *sdc,
    rtos_tick_t deadline)
{
    /* A busy card holds DO low (SanDisk SD Card Product Manual v2.2, 5.5) */
    uint8_t rx;
    for (;;) {
        if (if_spi_transfer(sdc->if_spi, NULL, &rx, 1, SPI_CS_KEEP) != 0) {
            return -1;
        }
        if (rx == 0xff) {
            return 0;
        }
        if (sdcard_expired(deadline)) {
            return -1;
        }
    }
}

int sdcard_send_command(
    sdcard_t *sdc,
    uint8_t command,
    uint32_t arg,
    rtos_tick_t deadline)
{
    uint8_t buf[6];

    /* Wait until not busy, for all commands except GO_TO_IDLE */
    if (command != SDCARD_CMD_GO_IDLE_STATE && sdcard_wait_ready(sdc, deadline) != 0) {
        D_COMMAND_PRINTLN("!cmd=%u: timeout", command);
        return -1;
    }

    /* Pack command and send */
    buf[0] = 0x40 | command;
    buf[1] = (arg >> 24) & 0xff;
    buf[2] = (arg >> 16) & 0xff;
    buf[3] = (arg >> 8) & 0xff;
    buf[4] = (arg >> 0) & 0xff;

    buf[5] = sdcard_crc7(buf, 5); /* CRC + end bit */

    if (if_spi_transfer(sdc->if_spi, buf, NULL, 6, SPI_CS_KEEP) != 0) {
        D_COMMAND_PRINTLN("!cmd=%u: transfer", command);
        return -1;
    }

    D_COMMAND_PRINTLN(
        "cmd=%3u: %02x | %02x %02x %02x %02x | %02x", command, buf[0], buf[1], buf[2], buf[3], buf[4], buf[5]);

    return 0;
}

uint8_t sdcard_read_r1(
    sdcard_t *sdc)
{
    uint8_t r1;
    int bytes_left = SDCARD_NCR_MAX_BYTES;
    do {
        if (if_spi_transfer(sdc->if_spi, NULL, &r1, 1, SPI_CS_KEEP) != 0) {
            return 0xff;
        }
    } while ((r1 & 0x80) != 0 && --bytes_left > 0);
    return r1;
}

uint8_t sdcard_command(
    sdcard_t *sdc,
    uint8_t command,
    uint32_t arg,
    rtos_tick_t deadline)
{
    if (0 != sdcard_send_command(sdc, command, arg, deadline)) {
        return 0xff;
    }
    return sdcard_read_r1(sdc);
}

int sdcard_read_u32(
    sdcard_t *sdc,
    uint32_t *value)
{
    uint8_t buf[4];
    if (if_spi_transfer(sdc->if_spi, NULL, buf, 4, SPI_CS_KEEP) != 0) {
        return -1;
    }
    *value = ((uint32_t) buf[0]) << 24 | ((uint32_t) buf[1]) << 16 | ((uint32_t) buf[2]) << 8 |
             ((uint32_t) buf[3]) << 0;
    return 0;
}

int sdcard_read_block(
    sdcard_t *sdc,
    uint8_t command,
    uint32_t arg,
    uint8_t *dst,
    int size,
    rtos_tick_t deadline)
{
    uint8_t crc[2];
    uint16_t exp_crc;

    if (sdcard_command(sdc, command, arg, deadline) != 0x00) {
        goto error;
    }

    if (sdcard_wait_token(sdc, deadline) != SDCARD_TOKEN_START_BLOCK) {
        goto error;
    }
    if (if_spi_transfer(sdc->if_spi, NULL, dst, size, SPI_CS_KEEP) != 0 ||
        if_spi_transfer(sdc->if_spi, NULL, crc, 2, SPI_CS_KEEP) != 0) {
        goto error;
    }

    exp_crc = crc16(dst, size, 0, CRC16_POLY_CCITT);
    if (crc[0] != (exp_crc >> 8) || crc[1] != (exp_crc & 0xff)) {
        goto error;
    }

    if_spi_release(sdc->if_spi);
    return 0;
error:
    if_spi_release(sdc->if_spi);
    return -1;
}

int sdcard_write_data(
    sdcard_t *sdc,
    uint8_t token,
    const uint8_t *src)
{
    uint16_t crc = crc16(src, SDCARD_BLOCK_SIZE, 0, CRC16_POLY_CCITT);
    /* NWR: at least one byte before the start token (SanDisk SD Card Product Manual v2.2, 5.24 Table 5-5) */
    uint8_t buf[2] = {0xff, token};
    uint8_t response;

    if (if_spi_transfer(sdc->if_spi, buf, NULL, 2, SPI_CS_KEEP) != 0 ||
        if_spi_transfer(sdc->if_spi, src, NULL, SDCARD_BLOCK_SIZE, SPI_CS_KEEP) != 0) {
        return -1;
    }
    buf[0] = crc >> 8;
    buf[1] = crc & 0xff;
    /* The data response token follows the CRC, then the card holds DO low while it programs (5.5, 5.18.6) */
    if (if_spi_transfer(sdc->if_spi, buf, NULL, 2, SPI_CS_KEEP) != 0 ||
        if_spi_transfer(sdc->if_spi, NULL, &response, 1, SPI_CS_KEEP) != 0) {
        return -1;
    }
    if ((response & SDCARD_DATA_RESPONSE_MASK) != SDCARD_DATA_RESPONSE_ACCEPTED) {
        D_ERROR_PRINTLN("sdcard:! data response %02x", response);
        return -1;
    }
    return sdcard_wait_ready(sdc, sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS));
}

/**
 * Returns true for a card of a successful initialization
 */
static bool sdcard_is_ready(
    const sdcard_t *sdc)
{
    return sdc->type == SDCARD_TYPE_BYTE_ADDRESS || sdc->type == SDCARD_TYPE_BLOCK_ADDRESS;
}

uint32_t sdcard_address(
    const sdcard_t *sdc,
    uint32_t sector)
{
    if (sdc->type == SDCARD_TYPE_BLOCK_ADDRESS) {
        return sector;
    }
    return sector * SDCARD_BLOCK_SIZE;
}

int sdcard_write_blocks(
    sdcard_t *sdc,
    const uint8_t *buff,
    uint32_t sector,
    uint32_t count)
{
    int res;
    uint32_t i;
    uint8_t status;
    rtos_tick_t deadline = sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS);

    if (count == 1) {
        res = sdcard_command(sdc, SDCARD_CMD_WRITE_BLOCK, sdcard_address(sdc, sector), deadline) == 0x00 ? 0 : -1;
        if (res == 0) {
            res = sdcard_write_data(sdc, SDCARD_TOKEN_START_BLOCK, buff);
        }
    } else {
        res = sdcard_command(sdc, SDCARD_CMD_WRITE_MULTIPLE_BLOCK, sdcard_address(sdc, sector), deadline) == 0x00 ? 0
                                                                                                                  : -1;
        if (res == 0) {
            for (i = 0; i < count && res == 0; i++) {
                res = sdcard_write_data(sdc, SDCARD_TOKEN_START_BLOCK_MULTI, buff + SDCARD_BLOCK_SIZE * i);
            }
            if (res == 0) {
                /* Stop Tran token, then NBR: up to one byte before the busy (5.19, 5.24 Table 5-5) */
                uint8_t stop[2] = {SDCARD_TOKEN_STOP_TRAN, 0xff};
                res = if_spi_transfer(sdc->if_spi, stop, NULL, 2, SPI_CS_KEEP);
                if (res == 0) {
                    res = sdcard_wait_ready(sdc, sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS));
                }
            } else {
                /* A rejected block in a multiple block write ends with CMD12 (5.18.6) */
                deadline = sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS);
                sdcard_command(sdc, SDCARD_CMD_STOP_TRANSMISSION, 0, deadline);
                sdcard_wait_ready(sdc, deadline);
            }
        }
    }

    /* Errors such as a write protect violation show only after programming, in the status (5.5) */
    status = sdcard_command(sdc, SDCARD_CMD_SEND_STATUS, 0, sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS));
    if (status == 0x00 && if_spi_transfer(sdc->if_spi, NULL, &status, 1, SPI_CS_KEEP) != 0) {
        status = 0xff;
    }

    if_spi_release(sdc->if_spi);
    return (res == 0 && status == 0x00) ? 0 : -1;
}

uint32_t sdcard_csd_bits(
    const uint8_t *csd,
    uint8_t msb,
    uint8_t width)
{
    /* Bit 127 of the CSD is the most significant bit of byte 0 */
    uint32_t value = 0;
    uint8_t i;
    for (i = 0; i < width; i++) {
        uint8_t bit = msb - i;
        value = (value << 1) | ((csd[15 - bit / 8] >> (bit % 8)) & 1);
    }
    return value;
}

int sdcard_sync(
    sdcard_t *sdc)
{
    /* Writes end after the busy of the card; this covers a card that still programs */
    int res = sdcard_wait_ready(sdc, sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS));

    if_spi_release(sdc->if_spi);
    return res;
}

uint32_t sdcard_get_sector_count(
    const sdcard_t *sdc)
{
    const uint8_t *csd = sdc->u.card.csd;

    if (sdcard_csd_bits(csd, 127, 2) == 1) {
        /* CSD 2.0: C_SIZE [69:48] in units of 512 KiB (SD Physical Layer Specification 3.00, 5.3.3) */
        return (sdcard_csd_bits(csd, 69, 22) + 1) << 10;
    }
    /*
     * CSD 1.0: (C_SIZE [73:62] + 1) * 2^(C_SIZE_MULT [49:47] + 2) blocks of 2^READ_BL_LEN [83:80] bytes
     * (SanDisk SD Card Product Manual v2.2, 3.5.3)
     */
    return (sdcard_csd_bits(csd, 73, 12) + 1) << (sdcard_csd_bits(csd, 49, 3) + 2 + sdcard_csd_bits(csd, 83, 4) - 9);
}

/**
 * Initializes the card; the caller stores the result in sdc
 *
 * @param type  the type of the card on success
 * @param card  the registers of the card on success
 */
int sdcard_init_card(
    sdcard_t *sdc,
    rtos_tick_t deadline,
    sdcard_type_t *type,
    sdcard_card_t *card)
{
    uint8_t r1;
    uint32_t hcs;
    uint32_t value;
    rtos_tick_t ready;
    int tries = SDCARD_GO_IDLE_TRIES;

    /* Startup with >=74 clock pulses deselected */
    if (if_spi_transfer(sdc->if_spi, NULL, NULL, 16, SPI_CS_OFF) != 0) {
        goto error;
    }

    /*
     * End a transfer that a reset interrupted, and the programming of a write. A card fresh from power-up is in SD bus
     * mode and drives DO only after CMD0 (5.2), so a low DO is a busy card or an undriven line held low: the wait ends
     * after the longest programming of a write, within the budget, and CMD0 follows either way
     */
    if (if_spi_transfer(sdc->if_spi, NULL, NULL, SDCARD_DRAIN_BYTES, SPI_CS_KEEP) != 0) {
        goto error;
    }
    ready = sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS);
    /* The wrapping comparison of sdcard_expired(): ready at or past the deadline */
    if ((rtos_tick_t) (ready - deadline) <= ((rtos_tick_t) -1) / 2) {
        ready = deadline;
    }
    sdcard_wait_ready(sdc, ready);

    /* CMD0 (GO_IDLE_STATE) resets the card */
    while (sdcard_command(sdc, SDCARD_CMD_GO_IDLE_STATE, 0, deadline) != SDCARD_R1_IDLE_STATE) {
        if (--tries == 0) {
            goto error;
        }
    }

    /* CMD8 is an illegal command for a card of version 1.x, which knows no HCS (Physical Layer 3.00, 4.3) */
    r1 = sdcard_command(sdc, SDCARD_CMD_SEND_IF_COND, SDCARD_IF_COND, deadline);
    if (r1 == SDCARD_R1_IDLE_STATE) {
        if (sdcard_read_u32(sdc, &value) != 0 || (value & 0xfff) != SDCARD_IF_COND) {
            goto error;
        }
        hcs = SDCARD_OCR_CCS;
    } else if (r1 == (SDCARD_R1_IDLE_STATE | SDCARD_R1_ILLEGAL_COMMAND)) {
        hcs = 0;
    } else {
        goto error;
    }

    /* ACMD41 until the card leaves the idle state */
    do {
        if ((sdcard_command(sdc, SDCARD_CMD_APP_CMD, 0, deadline) & ~SDCARD_R1_IDLE_STATE) != 0) {
            goto error;
        }
        r1 = sdcard_command(sdc, SDCARD_ACMD_SD_SEND_OP_COND, hcs, deadline);
        if ((r1 & ~SDCARD_R1_IDLE_STATE) != 0 || (r1 != 0x00 && sdcard_expired(deadline))) {
            goto error;
        }
    } while (r1 != 0x00);

    if (sdcard_command(sdc, SDCARD_CMD_READ_OCR, 0, deadline) != 0x00) {
        goto error;
    }
    if (sdcard_read_u32(sdc, &value) != 0) {
        goto error;
    }
    if ((value & SDCARD_OCR_CCS) != 0) {
        *type = SDCARD_TYPE_BLOCK_ADDRESS;
    } else {
        /* A 2 GB card has a block length of 1024 bytes; writes need 512 (SanDisk v2.2, 4.4.1 and 4.4.4) */
        *type = SDCARD_TYPE_BYTE_ADDRESS;
        if (sdcard_command(sdc, SDCARD_CMD_SET_BLOCKLEN, SDCARD_BLOCK_SIZE, deadline) != 0x00) {
            goto error;
        }
    }

    if_spi_release(sdc->if_spi);

    if (sdcard_read_block(sdc, SDCARD_CMD_SEND_CSD, 0, card->csd, 16, deadline) != 0) {
        D_ERROR_PRINTLN("sdcard:! can't read CSD");
        goto error;
    }

    /* CSD versions 1.0 and 2.0, with block lengths of at least 512 bytes for the shifts of sdcard_get_sector_count() */
    if (sdcard_csd_bits(card->csd, 127, 2) > 1 || sdcard_csd_bits(card->csd, 83, 4) < 9 ||
        sdcard_csd_bits(card->csd, 25, 4) < 9) {
        D_ERROR_PRINTLN("sdcard:! invalid CSD");
        goto error;
    }

    if (sdcard_read_block(sdc, SDCARD_CMD_SEND_CID, 0, card->cid, 16, deadline) != 0) {
        D_ERROR_PRINTLN("sdcard:! can't read CID");
        goto error;
    }

    if (sdcard_crc7(card->cid, 15) != card->cid[15]) {
        D_ERROR_PRINTLN("sdcard:! invalid CID CRC");
        goto error;
    }

    return 0;

error:
    if_spi_release(sdc->if_spi);
    return -1;
}

uint8_t sdcard_initialize(
    sdcard_t *sdc)
{
    rtos_tick_t deadline;
    sdcard_type_t type;
    sdcard_card_t card;
    int res;

    /* The unsigned difference wraps: a failure a whole tick range ago holds the next try back once more */
    if (sdc->type == SDCARD_TYPE_FAILED &&
        (rtos_tick_t) (rtos_tick_count() - sdc->u.failed) < rtos_ms_to_ticks(SDCARD_INIT_RETRY_MS)) {
        return 1;
    }

    deadline = sdcard_deadline(SDCARD_INIT_BUDGET_MS);
    /*
     * Neither configure can fail here: sdcard_init() ends the load if the bus rejects the pin or has no rate at or below
     * the startup limit. The pin stays the same, and the running limit is higher
     */
    (void) sdcard_spi_configure_startup(sdc);
    do {
        res = sdcard_init_card(sdc, deadline, &type, &card);
    } while (res != 0 && !sdcard_expired(deadline));
    (void) sdcard_spi_configure_running(sdc);

    if (res != 0) {
        sdc->type = SDCARD_TYPE_FAILED;
        sdc->u.failed = rtos_tick_count();
        return 1;
    }
    sdc->type = type;
    sdc->u.card = card;
    return 0;
}

/**
 * Forgets a card that does not accept SEND_STATUS after a failed read or write: removed, replaced by a card in SD bus
 * mode, or still in a read that ran into its timeout, where it rejects all commands (SanDisk SD Card Product Manual
 * v2.2, 5.10.1). The disk is then not ready, and the next access of FatFs initializes it again.
 *
 * A card that accepts it stays: the failure was a single one, such as a CRC error or a rejected block, which a new
 * initialization does not fix.
 *
 * @return true if the card stays
 */
bool sdcard_check_card(
    sdcard_t *sdc)
{
    uint8_t r1;

    /* 0xff also for a card still busy at the deadline */
    r1 = sdcard_command(sdc, SDCARD_CMD_SEND_STATUS, 0, sdcard_deadline(SDCARD_WRITE_TIMEOUT_MS));
    /* The second byte of R2: errors of the failed access, which the card clears by sending them */
    if ((r1 & 0x80) == 0 && if_spi_transfer(sdc->if_spi, NULL, NULL, 1, SPI_CS_KEEP) != 0) {
        r1 = 0xff;
    }
    if_spi_release(sdc->if_spi);

    if (r1 != 0x00) {
        D_ERROR_PRINTLN("sdcard:! status r1 %02x", r1);
        sdc->type = SDCARD_TYPE_NONE;
        return false;
    }
    return true;
}

/**
 * Makes the card ready for another try after a failed read
 *
 * @return false without a card, and for another card than before: a mounted file system does not belong to it
 */
bool sdcard_recover(
    sdcard_t *sdc)
{
    sdcard_card_t before = sdc->u.card;

    if (sdcard_check_card(sdc)) {
        return true;
    }
    if (sdcard_initialize(sdc) != 0) {
        return false;
    }
    if (memcmp(before.cid, sdc->u.card.cid, sizeof(before.cid)) != 0) {
        sdc->type = SDCARD_TYPE_NONE;
        return false;
    }
    return true;
}

int sdcard_read_blocks(
    sdcard_t *sdc,
    uint8_t *buff,
    uint32_t sector,
    uint32_t count)
{
    int retries = SDCARD_READ_RETRIES;
    uint32_t i = 0;

    while (i < count) {
        if (0 == sdcard_read_block(
                     sdc,
                     SDCARD_CMD_READ_SINGLE_BLOCK,
                     sdcard_address(sdc, sector + i),
                     buff + SDCARD_BLOCK_SIZE * i,
                     SDCARD_BLOCK_SIZE,
                     sdcard_deadline(SDCARD_READ_TIMEOUT_MS))) {
            i++;
        } else if (retries-- == 0) {
            sdcard_check_card(sdc);
            return -1;
        } else if (!sdcard_recover(sdc)) {
            return -1;
        }
    }
    return 0;
}

/**
 * Runs a job that needs an initialized card
 */
static int sdcard_exec_ready(
    sdcard_t *sdc,
    const sdcard_job_t *job)
{
    int res = 0;

    switch (job->job_id) {
    case SDCARD_JOB_ID_READ:
        res = sdcard_read_blocks(sdc, job->arg.read.buff, job->arg.read.sector, job->arg.read.count);
        break;

    case SDCARD_JOB_ID_WRITE:
        res = sdcard_write_blocks(sdc, job->arg.write.buff, job->arg.write.sector, job->arg.write.count);
        if (res != 0) {
            sdcard_check_card(sdc);
        }
        break;

    case SDCARD_JOB_ID_SYNC:
        res = sdcard_sync(sdc);
        break;

    case SDCARD_JOB_ID_SECTOR_COUNT:
        *job->arg.sector_count = sdcard_get_sector_count(sdc);
        break;

    case SDCARD_JOB_ID_INITIALIZE:
    case SDCARD_JOB_ID_STATUS:
        break;
    }
    return res;
}

void sdcard_task(
    void *storage)
{
    sdcard_t *sdc = (sdcard_t *) storage;
    sdcard_job_t job;
    int res;

    for (;;) {
        if (rtos_queue_receive(&sdc->jobs, &job, RTOS_WAIT_FOREVER)) {
            if (job.job_id == SDCARD_JOB_ID_INITIALIZE) {
                res = sdcard_initialize(sdc);
            } else if (!sdcard_is_ready(sdc)) {
                res = -1;
            } else {
                res = sdcard_exec_ready(sdc, &job);
            }
            rtos_task_notify(
                job.calling_task,
                RTOS_NOTIFY_JOB,
                (res == 0) ? SDCARD_NOTIFY_DONE : SDCARD_NOTIFY_DONE | SDCARD_NOTIFY_FAILED);
        }
    }
}

/**
 * Lets the task of the card run a job, and waits for its end
 */
static int sdcard_exec_job(
    sdcard_t *sdc,
    sdcard_job_t *job)
{
    uint32_t notify_value = 0;
    job->calling_task = rtos_task_current();

    rtos_task_notify_clear(RTOS_NOTIFY_JOB, SDCARD_NOTIFY_MASK);
    if (!rtos_queue_send(&sdc->jobs, job, RTOS_WAIT_FOREVER)) {
        return -1;
    }
    /*
     * Only the end of the job notifies RTOS_NOTIFY_JOB of the calling task. The loop and the clear above keep any other
     * notifier of the kind from returning before the job ends, which lets the caller change a buffer that the job
     * still reads or writes.
     */
    do {
        rtos_task_notify_wait(RTOS_NOTIFY_JOB, SDCARD_NOTIFY_MASK, &notify_value, RTOS_WAIT_FOREVER);
    } while ((notify_value & SDCARD_NOTIFY_DONE) == 0);
    return (notify_value & SDCARD_NOTIFY_FAILED) ? -1 : 0;
}

int sdcard_disk_initialize(
    void *storage)
{
    D_CALL_PRINTLN("sdcard_disk_initialize()");
    return sdcard_exec_job(storage, &(sdcard_job_t) {.job_id = SDCARD_JOB_ID_INITIALIZE});
}

bool sdcard_disk_is_ready(
    void *storage)
{
    D_CALL_PRINTLN("sdcard_disk_is_ready()");
    return sdcard_exec_job(storage, &(sdcard_job_t) {.job_id = SDCARD_JOB_ID_STATUS}) == 0;
}

int sdcard_disk_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    D_CALL_PRINTLN("sdcard_disk_read(%p, %lu, %lu)", dst, (unsigned long) sector, (unsigned long) count);
    return sdcard_exec_job(
        storage,
        &(sdcard_job_t) {
            .job_id = SDCARD_JOB_ID_READ,
            .arg.read = {.buff = dst, .sector = sector, .count = count},
        });
}

int sdcard_disk_write(
    void *storage,
    const uint8_t *src,
    uint32_t sector,
    uint32_t count)
{
    D_CALL_PRINTLN("sdcard_disk_write(%p, %lu, %lu)", src, (unsigned long) sector, (unsigned long) count);
    return sdcard_exec_job(
        storage,
        &(sdcard_job_t) {
            .job_id = SDCARD_JOB_ID_WRITE,
            .arg.write = {.buff = src, .sector = sector, .count = count},
        });
}

int sdcard_disk_sync(
    void *storage)
{
    D_CALL_PRINTLN("sdcard_disk_sync()");
    return sdcard_exec_job(storage, &(sdcard_job_t) {.job_id = SDCARD_JOB_ID_SYNC});
}

int sdcard_disk_get_sector_count(
    void *storage,
    uint32_t *count)
{
    D_CALL_PRINTLN("sdcard_disk_get_sector_count()");
    return sdcard_exec_job(storage, &(sdcard_job_t) {.job_id = SDCARD_JOB_ID_SECTOR_COUNT, .arg.sector_count = count});
}
