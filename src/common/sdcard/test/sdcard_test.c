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
 * Runs the module sdcard on a card in memory, behind the SPI and GPIO interfaces: an SDHC card that takes and gives a
 * byte at a time. Each transfer of the module fails once, in turn.
 */

#include "core/disk_access.h"
#include "core/file.h"
#include "core/interface_types.h"
#include "core/module.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "lib/crc.h"
#include "common/sdcard/sdcard_md.h"

#include "ff.h"
#include "diskio.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SDCARD_TEST_BLOCK 512
/* The size of the card: one unit of C_SIZE of the CSD */
#define SDCARD_TEST_BLOCKS 1024

typedef enum sdcard_test_state_e {
    SDCARD_TEST_COMMAND = 0,
    /* A write waits for the start token of a block */
    SDCARD_TEST_TOKEN,
    SDCARD_TEST_DATA
} sdcard_test_state_t;

/* What the line of the card gives */
typedef enum sdcard_test_line_e {
    SDCARD_TEST_LINE_CARD = 0,
    /* No card: the pull-up */
    SDCARD_TEST_LINE_HIGH,
    /* A card that is busy for ever, or a line that nothing holds */
    SDCARD_TEST_LINE_LOW
} sdcard_test_line_t;

typedef enum sdcard_test_event_e {
    SDCARD_TEST_REMOVE = 0,
    SDCARD_TEST_HANG,
    /* Another card in the place of the first one */
    SDCARD_TEST_CHANGE
} sdcard_test_event_t;

/* The time passes in steps, each after some bytes without an answer of a card: fewer than on a bus, so that the waits
 * end soon */
#define SDCARD_TEST_STEP_BYTES 100
#define SDCARD_TEST_STEP_MS    10

typedef struct sdcard_test_card_s {
    /* First, so the interface is the card */
    if_spi_t spi;
    if_gpio_t cs;
    if_gpio_t *spi_cs;

    sdcard_test_state_t state;
    bool selected;
    /* Clocks without the chip select */
    int clocks_off;
    bool idle;
    bool multiple;
    uint32_t sector;

    /* The bytes of a command or of a block with its CRC */
    uint8_t in[SDCARD_TEST_BLOCK + 2];
    int in_count;
    /* The bytes that the card sends next, then 0xff */
    uint8_t out[SDCARD_TEST_BLOCK + 32];
    int out_count;
    int out_pos;

    uint8_t (*blocks)[SDCARD_TEST_BLOCK];
    /* The last byte of the serial number of the card */
    uint8_t serial;
    /* After CMD0: a card in the mode of the SD bus takes no other command */
    bool spi_mode;

    sdcard_test_line_t line;
    int bytes_silent;
    /* The bytes up to the event, 0 for none */
    int event_in;
    sdcard_test_event_t event;

    /* The transfers up to the one that fails, 0 for none, and what a failed one leaves in the rx buffer */
    int fail_in;
    uint8_t fail_fill;

    bool fail_configure;
    /* The slowest rate of the bus, and the limit that the module gave last */
    uint32_t min_baud_rate;
    uint32_t max_baud_rate;
    bool rate_refused;

    /* The number of data blocks since the last reset of it, in both directions. Of the blocks from bad_first to
     * bad_last, the first one being 1, the line inverts the bit bad_bit, or the card rejects the block for its memory */
    int block_count;
    int bad_first;
    int bad_last;
    /* In the data and the checksum, or -1 for a rejected block */
    int bad_bit;
} sdcard_test_card_t;

#define SDCARD_TEST_BAD_REJECT -1

static uint8_t sdcard_test_first[SDCARD_TEST_BLOCKS][SDCARD_TEST_BLOCK];
static uint8_t sdcard_test_second[SDCARD_TEST_BLOCKS][SDCARD_TEST_BLOCK];

static sdcard_test_card_t sdcard_test_card = {.blocks = sdcard_test_first};

static disk_access_t *sdcard_test_disk;

static uint8_t sdcard_test_buffer[2 * SDCARD_TEST_BLOCK];
static uint8_t sdcard_test_copy[SDCARD_TEST_BLOCKS][SDCARD_TEST_BLOCK];

static bool sdcard_test_second_kept(
    void)
{
    unsigned int i;

    for (i = 0; i < sizeof(sdcard_test_second); i++) {
        if (((const uint8_t *) sdcard_test_second)[i] != 0x5a) {
            return false;
        }
    }
    return true;
}

/**
 * Counts a block, and tells if it is a bad one
 */
static bool sdcard_test_is_bad(
    sdcard_test_card_t *card)
{
    card->block_count++;
    return card->block_count >= card->bad_first && card->block_count <= card->bad_last;
}

static void sdcard_test_send(
    sdcard_test_card_t *card,
    const uint8_t *data,
    int size)
{
    memcpy(&card->out[card->out_count], data, size);
    card->out_count += size;
}

/* A block with its start token and CRC */
static void sdcard_test_send_block(
    sdcard_test_card_t *card,
    const uint8_t *data,
    int size)
{
    uint16_t crc = crc16(data, size, 0, CRC16_POLY_CCITT);

    sdcard_test_send(card, (uint8_t[]) {0xff, 0xfe}, 2);
    sdcard_test_send(card, data, size);
    sdcard_test_send(card, (uint8_t[]) {crc >> 8, crc & 0xff}, 2);
}

/* The checksum of a CID with the end bit */
static uint8_t sdcard_test_crc7(
    const uint8_t *data,
    int size)
{
    uint8_t crc = 0;
    int i;

    for (i = 0; i < 8 * size; i++) {
        crc = (uint8_t) (crc << 1 ^ (((data[i / 8] << i % 8 ^ crc) & 0x80) ? 0x12 : 0));
    }
    return crc | 1;
}

static void sdcard_test_run_command(
    sdcard_test_card_t *card)
{
    /* CSD 2.0, blocks of 512 bytes; and a CID with its CRC7 */
    static const uint8_t csd[16] = {0x40, 0, 0, 0, 0, 0x59, 0, 0, 0, 0, 0x7f, 0x80, 0x0a, 0x40, 0, 0};
    uint8_t cid[16] = {0};
    uint32_t arg = (uint32_t) card->in[1] << 24 | card->in[2] << 16 | card->in[3] << 8 | card->in[4];
    uint8_t command = card->in[0] & 0x3f;

    card->out_count = 0;
    card->out_pos = 0;
    card->state = SDCARD_TEST_COMMAND;
    if (command == 0) {
        card->spi_mode = true;
        card->idle = true;
    } else if (!card->spi_mode) {
        return;
    } else if (command == 41) {
        card->idle = false;
    }
    /* NCR of one byte, then R1 */
    sdcard_test_send(card, (uint8_t[]) {0xff, card->idle}, 2);

    switch (command) {
    case 8:
        sdcard_test_send(card, &card->in[1], 4);
        break;
    case 9:
        sdcard_test_send_block(card, csd, sizeof(csd));
        break;
    case 10:
        cid[14] = card->serial;
        cid[15] = sdcard_test_crc7(cid, 15);
        sdcard_test_send_block(card, cid, sizeof(cid));
        break;
    case 13:
        sdcard_test_send(card, (uint8_t[]) {0}, 1);
        break;
    case 17:
        sdcard_test_send_block(card, card->blocks[arg % SDCARD_TEST_BLOCKS], SDCARD_TEST_BLOCK);
        if (sdcard_test_is_bad(card)) {
            /* The data ends with the checksum */
            card->out[card->out_count - (SDCARD_TEST_BLOCK + 2) + card->bad_bit / 8] ^= 0x80 >> card->bad_bit % 8;
        }
        break;
    case 24:
    case 25:
        card->state = SDCARD_TEST_TOKEN;
        card->multiple = command == 25;
        card->sector = arg;
        break;
    case 58:
        sdcard_test_send(card, (uint8_t[]) {0xc0, 0, 0, 0}, 4);
        break;
    }
}

static void sdcard_test_end_block(
    sdcard_test_card_t *card)
{
    bool bad = sdcard_test_is_bad(card);
    bool rejected = bad && card->bad_bit == SDCARD_TEST_BAD_REJECT;
    uint16_t crc;
    bool ok;

    if (bad && !rejected) {
        card->in[card->bad_bit / 8] ^= 0x80 >> card->bad_bit % 8;
    }
    crc = crc16(card->in, SDCARD_TEST_BLOCK, 0, CRC16_POLY_CCITT);
    ok = card->in[SDCARD_TEST_BLOCK] == crc >> 8 && card->in[SDCARD_TEST_BLOCK + 1] == (crc & 0xff);

    card->out_count = 0;
    card->out_pos = 0;
    if (ok && !rejected) {
        memcpy(card->blocks[card->sector++ % SDCARD_TEST_BLOCKS], card->in, SDCARD_TEST_BLOCK);
    }
    /* The data response, accepted, CRC error or write error, then two bytes of busy */
    sdcard_test_send(card, (uint8_t[]) {!ok ? 0xeb : rejected ? 0xed : 0xe5, 0, 0}, 3);
    card->state = card->multiple ? SDCARD_TEST_TOKEN : SDCARD_TEST_COMMAND;
}

static void sdcard_test_run_event(
    sdcard_test_card_t *card)
{
    card->state = SDCARD_TEST_COMMAND;
    card->in_count = 0;
    card->out_count = 0;
    card->out_pos = 0;
    card->spi_mode = false;
    switch (card->event) {
    case SDCARD_TEST_REMOVE:
        card->line = SDCARD_TEST_LINE_HIGH;
        break;
    case SDCARD_TEST_HANG:
        card->line = SDCARD_TEST_LINE_LOW;
        break;
    case SDCARD_TEST_CHANGE:
        card->blocks = sdcard_test_second;
        card->serial++;
        break;
    }
}

static uint8_t sdcard_test_exchange(
    sdcard_test_card_t *card,
    uint8_t rx)
{
    uint8_t tx;

    if (card->event_in > 0 && --card->event_in == 0) {
        sdcard_test_run_event(card);
    }
    if (card->line != SDCARD_TEST_LINE_CARD) {
        if (++card->bytes_silent % SDCARD_TEST_STEP_BYTES == 0) {
            xTaskCatchUpTicks(rtos_ms_to_ticks(SDCARD_TEST_STEP_MS));
        }
        return card->line == SDCARD_TEST_LINE_HIGH ? 0xff : 0x00;
    }
    tx = card->out_pos < card->out_count ? card->out[card->out_pos++] : 0xff;
    if (card->state == SDCARD_TEST_DATA) {
        card->in[card->in_count++] = rx;
        if (card->in_count == SDCARD_TEST_BLOCK + 2) {
            card->in_count = 0;
            sdcard_test_end_block(card);
        }
    } else if (card->in_count > 0 || (rx & 0xc0) == 0x40) {
        card->in[card->in_count++] = rx;
        if (card->in_count == 6) {
            card->in_count = 0;
            sdcard_test_run_command(card);
        }
    } else if (card->state == SDCARD_TEST_TOKEN) {
        if (rx == (card->multiple ? 0xfc : 0xfe)) {
            card->state = SDCARD_TEST_DATA;
        } else if (rx == 0xfd) {
            card->state = SDCARD_TEST_COMMAND;
        }
    }
    return tx;
}

static uint32_t sdcard_test_spi_get_min_baud_rate(
    const if_spi_t *iface)
{
    return ((const sdcard_test_card_t *) iface)->min_baud_rate;
}

static int sdcard_test_spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    sdcard_test_card_t *card = (sdcard_test_card_t *) iface;

    card->max_baud_rate = config->max_baud_rate;
    /* As a driver without a matching rate, which returns before it stores the chip select */
    card->rate_refused = config->max_baud_rate < card->min_baud_rate;
    if (card->fail_configure || card->rate_refused) {
        return -1;
    }
    card->spi_cs = if_gpio_get(config->cs);
    if_gpio_set_value(config->cs, true);
    return 0;
}

static void sdcard_test_spi_release(
    if_spi_t *iface)
{
    if_gpio_t *cs = ((sdcard_test_card_t *) iface)->spi_cs;

    cs->set_value(cs, true);
}

/* A failed transfer reaches the card with half of its bytes */
static int sdcard_test_spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    sdcard_test_card_t *card = (sdcard_test_card_t *) iface;
    bool fail = card->fail_in > 0 && --card->fail_in == 0;
    int count = fail ? length / 2 : length;
    uint8_t rx;
    int i;

    card->spi_cs->set_value(card->spi_cs, cs == SPI_CS_OFF);
    card->clocks_off += cs == SPI_CS_OFF ? 8 * length : 0;
    for (i = 0; i < count; i++) {
        rx = card->selected ? sdcard_test_exchange(card, tx_buf != NULL ? tx_buf[i] : 0xff) : 0xff;
        if (rx_buf != NULL) {
            rx_buf[i] = rx;
        }
    }
    if (fail && rx_buf != NULL) {
        memset(rx_buf, card->fail_fill, length);
    }
    if (cs == SPI_CS_RELEASE) {
        card->spi_cs->set_value(card->spi_cs, true);
    }
    return fail ? -1 : 0;
}

static void sdcard_test_cs(
    if_gpio_t *iface,
    bool value)
{
    sdcard_test_card.selected = !value;
    if (value) {
        sdcard_test_card.out_count = 0;
        sdcard_test_card.out_pos = 0;
    }
}

/* As FatFs, which initializes a disk again when it is not ready; the card is volume 1, after int */
static bool sdcard_test_ready(
    void)
{
    return disk_access_is_ready(sdcard_test_disk) || (disk_initialize(1) & STA_NOINIT) == 0;
}

static void sdcard_test_fill(
    uint8_t *data,
    int size,
    uint8_t seed)
{
    int i;

    for (i = 0; i < size; i++) {
        data[i] = (uint8_t) (seed + i * 7 + i / 256);
    }
}

/**
 * Puts the first card back, with nothing due; after a removed one, waits for the time in which no
 * initialization is tried
 */
static void sdcard_test_insert(
    void)
{
    sdcard_test_card.line = SDCARD_TEST_LINE_CARD;
    sdcard_test_card.event_in = 0;
    sdcard_test_card.blocks = sdcard_test_first;
    sdcard_test_card.serial = 0;
    sdcard_test_card.spi_mode = false;
    if (sdcard_test_card.event != SDCARD_TEST_CHANGE) {
        xTaskCatchUpTicks(rtos_ms_to_ticks(4001));
    }
    /* A driver that still has the other card finds the change in an access that fails */
    disk_access_read(sdcard_test_disk, sdcard_test_buffer, 0, 1);
}

/**
 * A device that does not accept its configuration, then a card that comes after the load
 *
 * @verifies nffwcom-dev-4@1
 */
TEST sdcard_test_create(
    void)
{
    const md_decl_t *decl = &sdcard_md_sdcard;
    md_arg_t args[2];
    uint32_t sectors;

    sdcard_test_card.spi.get_min_baud_rate = sdcard_test_spi_get_min_baud_rate;
    sdcard_test_card.spi.configure = sdcard_test_spi_configure;
    sdcard_test_card.spi.transfer = sdcard_test_spi_transfer;
    sdcard_test_card.spi.release = sdcard_test_spi_release;
    sdcard_test_card.cs.set_value = sdcard_test_cs;
    args[SDCARD_ARG_SPI].iface = test_if_handle(&sdcard_test_card.spi.header, PP_SPI);
    args[SDCARD_ARG_CS].iface = test_if_handle(&sdcard_test_card.cs.header, PP_GPIO);

    sdcard_test_card.fail_configure = true;
    ASSERT_EQ(-1, decl->init(decl, "ext", args, test_alloc(*decl->storage_size)));
    ASSERT_EQ(NULL, disk_access_get("ext"));
    sdcard_test_card.fail_configure = false;

    sdcard_test_card.line = SDCARD_TEST_LINE_HIGH;
    ASSERT_EQ(0, decl->init(decl, "ext", args, test_alloc(*decl->storage_size)));
    sdcard_test_disk = disk_access_get("ext");
    ASSERT(sdcard_test_disk != NULL);
    ASSERT_FALSE(sdcard_test_ready());
    sdcard_test_insert();
    ASSERT(sdcard_test_ready());
    /* At least 74 clocks before CMD0; and the card is free after each job */
    ASSERT(sdcard_test_card.clocks_off >= 74);
    ASSERT_FALSE(sdcard_test_card.selected);
    /* C_SIZE of the CSD is 0: one unit of 512 KiB */
    ASSERT_EQ(0, disk_access_get_sector_count(sdcard_test_disk, &sectors));
    ASSERT_EQ(SDCARD_TEST_BLOCKS, sectors);
    PASS();
}

/**
 * The start of a card is at most at 400 kHz, and faster only on a bus that cannot go as low
 */
TEST sdcard_test_startup_rate(
    void)
{
    static const struct {
        uint32_t min;
        uint32_t max;
        bool refused;
    } rates[] = {
        /* The RP2350, the nRF52840, and the STM32F7 on APB1 and on APB2 */
        {2307, 400000, false},
        {125000, 400000, false},
        {210937, 400000, false},
        {421875, 422000, false},
        /* The limits */
        {400000, 400000, false},
        {400001, 422000, false},
        {422001, 422000, true},
    };
    const md_decl_t *decl = &sdcard_md_sdcard;
    md_arg_t args[2];
    size_t i;

    args[SDCARD_ARG_SPI].iface = test_if_handle(&sdcard_test_card.spi.header, PP_SPI);
    args[SDCARD_ARG_CS].iface = test_if_handle(&sdcard_test_card.cs.header, PP_GPIO);
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        sdcard_test_card.min_baud_rate = rates[i].min;
        /* The name is in use: the rest of the firmware has no second card after this */
        ASSERT_EQ(-1, decl->init(decl, "ext", args, test_alloc(*decl->storage_size)));
        ASSERT_EQ(rates[i].max, sdcard_test_card.max_baud_rate);
        ASSERT_EQ(rates[i].refused, sdcard_test_card.rate_refused);
    }
    sdcard_test_card.min_baud_rate = 0;
    PASS();
}

/*
 * A write with a failed transfer reports an error, also when the card has stored the data. The same write succeeds
 * then: the card is in no state that the module does not get it out of.
 */
TEST sdcard_test_write(
    int count,
    uint8_t fill)
{
    uint8_t data[2 * SDCARD_TEST_BLOCK];
    int result;
    int failed = 0;
    int left;
    int i;

    sdcard_test_card.fail_fill = fill;
    for (i = 1;; i++) {
        ASSERT(sdcard_test_ready());
        sdcard_test_fill(data, sizeof(data), (uint8_t) i);
        sdcard_test_card.fail_in = i;
        result = disk_access_write(sdcard_test_disk, data, 2, count);
        left = sdcard_test_card.fail_in;
        sdcard_test_card.fail_in = 0;
        ASSERT_FALSE(sdcard_test_card.selected);
        if (left > 0) {
            break;
        }
        ASSERT_EQ_FMT(-1, result, "%d");
        failed++;

        ASSERT(sdcard_test_ready());
        ASSERT_EQ_FMT(0, disk_access_write(sdcard_test_disk, data, 2, count), "%d");
        ASSERT_MEM_EQ(data, sdcard_test_card.blocks[2], count * SDCARD_TEST_BLOCK);
    }
    ASSERT_EQ_FMT(0, result, "%d");
    /* The command, the block in four transfers and the status at least */
    ASSERT(failed > 6);
    PASS();
}

/* A read with a failed transfer is tried again, and gives the data of the card */
TEST sdcard_test_read(
    uint8_t fill)
{
    uint8_t data[2 * SDCARD_TEST_BLOCK];
    int left;
    int i;

    sdcard_test_card.fail_fill = fill;
    for (i = 1;; i++) {
        ASSERT(sdcard_test_ready());
        sdcard_test_fill(sdcard_test_card.blocks[4], sizeof(data), (uint8_t) i);
        memset(data, 0, sizeof(data));
        sdcard_test_card.fail_in = i;
        ASSERT_EQ_FMT(0, disk_access_read(sdcard_test_disk, data, 4, 2), "%d");
        left = sdcard_test_card.fail_in;
        sdcard_test_card.fail_in = 0;
        ASSERT_MEM_EQ(sdcard_test_card.blocks[4], data, sizeof(data));
        if (left > 0) {
            break;
        }
    }
    ASSERT(i > 10);
    PASS();
}

static void sdcard_test_set_bad(
    int first,
    int last,
    int bit)
{
    sdcard_test_card.block_count = 0;
    sdcard_test_card.bad_first = first;
    sdcard_test_card.bad_last = last;
    sdcard_test_card.bad_bit = bit;
}

/**
 * A block with one wrong bit on the line, or one that the card rejects, and no other fault: the write reports an error,
 * and the same write succeeds then
 *
 * @param count blocks of the write
 * @param bad the bad one of them, from 1
 * @verifies nffwcom-card-2@1
 */
TEST sdcard_test_bad_write(
    int count,
    int bad,
    int bit)
{
    /* Other data than the write before */
    static uint8_t seed = 100;
    uint8_t data[2 * SDCARD_TEST_BLOCK];
    uint8_t before[SDCARD_TEST_BLOCK];

    ASSERT(sdcard_test_ready());
    sdcard_test_fill(data, sizeof(data), seed++);
    memcpy(before, sdcard_test_card.blocks[2 + bad - 1], sizeof(before));
    ASSERT(memcmp(before, &data[(bad - 1) * SDCARD_TEST_BLOCK], sizeof(before)) != 0);
    sdcard_test_set_bad(bad, bad, bit);
    ASSERT_EQ_FMT(-1, disk_access_write(sdcard_test_disk, data, 2, count), "%d");
    ASSERT_MEM_EQ(before, sdcard_test_card.blocks[2 + bad - 1], sizeof(before));

    sdcard_test_set_bad(0, 0, 0);
    ASSERT_EQ_FMT(0, disk_access_write(sdcard_test_disk, data, 2, count), "%d");
    ASSERT_MEM_EQ(data, sdcard_test_card.blocks[2], count * SDCARD_TEST_BLOCK);
    PASS();
}

/**
 * A block with one wrong bit on the line: a read that gets the right one in another try gives it, and a read that never
 * gets it reports an error
 *
 * @verifies nffwcom-card-2@1
 */
TEST sdcard_test_bad_read(
    int bit)
{
    uint8_t data[2 * SDCARD_TEST_BLOCK];

    ASSERT(sdcard_test_ready());
    sdcard_test_fill(sdcard_test_card.blocks[4], sizeof(data), (uint8_t) (bit + 5));
    memset(data, 0, sizeof(data));
    sdcard_test_set_bad(2, 2, bit);
    ASSERT_EQ_FMT(0, disk_access_read(sdcard_test_disk, data, 4, 2), "%d");
    ASSERT_MEM_EQ(sdcard_test_card.blocks[4], data, sizeof(data));
    ASSERT_EQ(3, sdcard_test_card.block_count);

    sdcard_test_set_bad(2, 1000, bit);
    ASSERT_EQ_FMT(-1, disk_access_read(sdcard_test_disk, data, 4, 2), "%d");
    sdcard_test_set_bad(0, 0, 0);
    ASSERT_EQ_FMT(0, disk_access_read(sdcard_test_disk, data, 4, 2), "%d");
    ASSERT_MEM_EQ(sdcard_test_card.blocks[4], data, sizeof(data));
    PASS();
}

/*
 * The first file includes a file on the card, by the name of the node, and the load executes it
 *
 * @verifies nffwcom-card-1@1
 */
TEST sdcard_test_include(
    void)
{
    static const char boot[] = "begin b 0.1\nvar first float 1\nend b\ninc /ext/app/main.nfnet\n";
    static const char app[] = "begin a 0.1\nvar second float 2\nend a\n";
    static BYTE work[FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_FAT};
    const float *value;
    lk_type_t type;

    ASSERT_EQ(FR_OK, f_mkfs("/ext", &parm, work, sizeof(work)));
    ASSERT_EQ(FR_OK, f_mkdir("/ext/app"));
    ASSERT_EQ(0, test_disk_file("/ext/app/main.nfnet", app, sizeof(app) - 1));
    ASSERT_EQ_FMT(0, test_disk_load(boot, sizeof(boot) - 1), "%d");
    value = lk_find("@second", &type);
    ASSERT(value != NULL);
    ASSERT_EQ(2.0f, *value);
    PASS();
}

/**
 * Returns the next byte of an event in an access to two blocks: each one of the commands, tokens and checksums, and some
 * of the data
 */
static int sdcard_test_next(
    int i)
{
    bool data = (i > 40 && i < 480) || (i > 580 && i < 980);

    return data ? i + 61 : i + 1;
}

/*
 * Longest times of an access in ms, from the timeouts of sdcard.c. A read: 3 tries of 100 ms, the status after each of
 * up to 500 ms, and 2 initializations of 1 s. A write: the command or the block, its end, and two times the status
 */
#define SDCARD_TEST_READ_MS  (3 * 100 + 3 * 500 + 2 * 1000)
#define SDCARD_TEST_WRITE_MS (4 * 500)
#define SDCARD_TEST_INIT_MS  1000
/* The ticks that each wait rounds up to, and the bytes without a wait */
#define SDCARD_TEST_SLACK_MS 100

/*
 * The card stops in turn at each byte of a read and of a write of two blocks, and at some within the data, with each
 * level of the line. The access ends with an error within its limit, and so does each later one, also with no card from
 * the start. The card works again once it is back.
 *
 * @verifies nffwcom-card-3@1
 */
TEST sdcard_test_remove(
    sdcard_test_event_t event,
    bool write)
{
    const uint32_t limit = write ? SDCARD_TEST_WRITE_MS : SDCARD_TEST_READ_MS;
    uint32_t start;
    uint32_t elapsed;
    uint32_t longest = 0;
    bool removed;
    int result;
    int i;

    for (i = 1;; i = sdcard_test_next(i)) {
        ASSERT(sdcard_test_ready());
        sdcard_test_card.event = event;
        sdcard_test_card.event_in = i;
        start = rtos_tick_count();
        result = write ? disk_access_write(sdcard_test_disk, sdcard_test_buffer, 600, 2)
                       : disk_access_read(sdcard_test_disk, sdcard_test_buffer, 600, 2);
        elapsed = rtos_ticks_to_ms(rtos_tick_count() - start);
        removed = sdcard_test_card.event_in == 0;
        sdcard_test_card.event_in = 0;
        if (!removed) {
            break;
        }
        longest = elapsed > longest ? elapsed : longest;
        /*
         * The data can be complete before the event, as the status after it. A line that stays low from the first byte
         * of a block on gives zeros with the right checksum, which is 0
         */
        ASSERT(result != 0 || i > 2 * SDCARD_TEST_BLOCK || (event == SDCARD_TEST_HANG && !write));
        ASSERT_FALSE(sdcard_test_card.selected);
        ASSERT(elapsed <= limit + SDCARD_TEST_SLACK_MS);

        start = rtos_tick_count();
        ASSERT_EQ(-1, disk_access_read(sdcard_test_disk, sdcard_test_buffer, 600, 1));
        ASSERT(rtos_ticks_to_ms(rtos_tick_count() - start) <= SDCARD_TEST_READ_MS + SDCARD_TEST_SLACK_MS);
        start = rtos_tick_count();
        ASSERT_FALSE(sdcard_test_ready());
        ASSERT(rtos_ticks_to_ms(rtos_tick_count() - start) <= SDCARD_TEST_INIT_MS + SDCARD_TEST_SLACK_MS);
        sdcard_test_insert();
    }
    ASSERT_EQ(0, result);
    ASSERT(i > 2 * SDCARD_TEST_BLOCK);
    printf("%s, event %d: longest %u ms\n", write ? "write" : "read", (int) event, (unsigned) longest);
    PASS();
}

/*
 * Another card takes the place of the first one at the same bytes. The access ends with an error, and the other card
 * keeps its content
 *
 * @verifies nffwcom-card-4@1
 */
TEST sdcard_test_change(
    bool write)
{
    int i;
    int result;
    bool changed;

    memset(sdcard_test_second, 0x5a, sizeof(sdcard_test_second));
    memset(sdcard_test_first[600], 0xa5, 2 * SDCARD_TEST_BLOCK);
    for (i = 1;; i = sdcard_test_next(i)) {
        ASSERT(sdcard_test_ready());
        memset(sdcard_test_buffer, 0xa5, sizeof(sdcard_test_buffer));
        sdcard_test_card.event = SDCARD_TEST_CHANGE;
        sdcard_test_card.event_in = i;
        result = write ? disk_access_write(sdcard_test_disk, sdcard_test_buffer, 600, 2)
                       : disk_access_read(sdcard_test_disk, sdcard_test_buffer, 600, 2);
        changed = sdcard_test_card.event_in == 0;
        sdcard_test_card.event_in = 0;
        if (!changed) {
            break;
        }
        ASSERT(result != 0 || i > 2 * SDCARD_TEST_BLOCK);
        ASSERT(sdcard_test_second_kept());
        if (!write && result == 0) {
            ASSERT_MEM_EQ(sdcard_test_first[600], sdcard_test_buffer, 2 * SDCARD_TEST_BLOCK);
        }
        sdcard_test_insert();
    }
    ASSERT_EQ(0, result);
    PASS();
}

/* As the recorder: writes to an open file with a sync from time to time */
TEST sdcard_test_change_file(
    void)
{
    static BYTE work[FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_FAT};
    static FIL fil;
    UINT written;
    FRESULT res;
    int changes = 0;
    int i;
    int j;

    ASSERT_EQ(FR_OK, f_mkfs("/ext", &parm, work, sizeof(work)));
    /* Both cards have a file system, so that FatFs accepts the other one */
    memcpy(sdcard_test_second, sdcard_test_first, sizeof(sdcard_test_second));
    memcpy(sdcard_test_copy, sdcard_test_second, sizeof(sdcard_test_copy));
    for (i = 1;; i += 97) {
        res = f_open(&fil, "/ext/rec", FA_WRITE | FA_CREATE_ALWAYS);
        ASSERT_EQ_FMT(FR_OK, res, "%d");
        sdcard_test_card.event = SDCARD_TEST_CHANGE;
        sdcard_test_card.event_in = i;
        for (j = 0; j < 4; j++) {
            f_write(&fil, sdcard_test_buffer, sizeof(sdcard_test_buffer), &written);
            f_sync(&fil);
        }
        res = f_close(&fil);
        if (sdcard_test_card.event_in > 0) {
            break;
        }
        changes++;
        ASSERT_MEM_EQ(sdcard_test_copy, sdcard_test_second, sizeof(sdcard_test_copy));
        sdcard_test_insert();
    }
    sdcard_test_card.event_in = 0;
    ASSERT_EQ(FR_OK, res);
    ASSERT(changes > 40);
    PASS();
}

SUITE(sdcard_suite)
{
    /* The first and the last bit of the data and of the checksum */
    static const int bits[] = {0, 8 * SDCARD_TEST_BLOCK - 1, 8 * SDCARD_TEST_BLOCK, 8 * SDCARD_TEST_BLOCK + 15};
    unsigned int i;

    RUN_TEST(sdcard_test_create);
    RUN_TEST(sdcard_test_startup_rate);
    RUN_TESTp(sdcard_test_write, 1, 0x00);
    RUN_TESTp(sdcard_test_write, 1, 0xff);
    RUN_TESTp(sdcard_test_write, 2, 0x00);
    RUN_TESTp(sdcard_test_write, 2, 0xff);
    RUN_TESTp(sdcard_test_read, 0x00);
    RUN_TESTp(sdcard_test_read, 0xff);
    for (i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
        RUN_TESTp(sdcard_test_bad_write, 1, 1, bits[i]);
        RUN_TESTp(sdcard_test_bad_write, 2, 1, bits[i]);
        RUN_TESTp(sdcard_test_bad_write, 2, 2, bits[i]);
        RUN_TESTp(sdcard_test_bad_read, bits[i]);
    }
    RUN_TESTp(sdcard_test_bad_write, 1, 1, SDCARD_TEST_BAD_REJECT);
    RUN_TESTp(sdcard_test_bad_write, 2, 1, SDCARD_TEST_BAD_REJECT);
    RUN_TESTp(sdcard_test_bad_write, 2, 2, SDCARD_TEST_BAD_REJECT);
    RUN_TEST(sdcard_test_include);
    RUN_TESTp(sdcard_test_remove, SDCARD_TEST_REMOVE, false);
    RUN_TESTp(sdcard_test_remove, SDCARD_TEST_REMOVE, true);
    RUN_TESTp(sdcard_test_remove, SDCARD_TEST_HANG, false);
    RUN_TESTp(sdcard_test_remove, SDCARD_TEST_HANG, true);
    RUN_TESTp(sdcard_test_change, false);
    RUN_TESTp(sdcard_test_change, true);
    RUN_TEST(sdcard_test_change_file);
}

GREATEST_MAIN_DEFS();

static void sdcard_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(sdcard_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, sdcard_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
