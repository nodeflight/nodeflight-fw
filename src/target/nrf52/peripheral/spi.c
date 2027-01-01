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

#include "core/peripheral.h"
#include "core/config.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "target/nrf52/peripheral/spi.h"
#include "target/nrf52/resource/gpio.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include "nrf.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* All pages are of the nRF52840 Product Specification v1.7 */

/* As the UART: below the edge interrupts of gpio.c, above USB, see FreeRTOSConfig.h */
#define SPI_IRQ_PRIORITY 5

/* Width of TXD.MAXCNT and RXD.MAXCNT (6.25.6.21, page 420) */
#define SPI_COUNT_MAX 0xffff

typedef struct spi_frequency_s spi_frequency_t;

struct spi_frequency_s {
    uint32_t baud_rate;
    uint32_t value;
};

/* All that SPIM0 to SPIM2 have (6.25.6.19, page 420), fastest first */
static const spi_frequency_t spi_frequencies[] = {
    {8000000, SPIM_FREQUENCY_FREQUENCY_M8},
    {4000000, SPIM_FREQUENCY_FREQUENCY_M4},
    {2000000, SPIM_FREQUENCY_FREQUENCY_M2},
    {1000000, SPIM_FREQUENCY_FREQUENCY_M1},
    {500000, SPIM_FREQUENCY_FREQUENCY_K500},
    {250000, SPIM_FREQUENCY_FREQUENCY_K250},
    {125000, SPIM_FREQUENCY_FREQUENCY_K125},
};

#define SPI_FREQUENCY_COUNT (sizeof(spi_frequencies) / sizeof(spi_frequencies[0]))

static uint32_t spi_get_min_baud_rate(const if_spi_t *iface);

static int spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config);

static void spi_release(if_spi_t *iface);

static int spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs);

static spi_if_t *spi_interfaces[PERIPHERAL_INDEX_SPI_UNITS] = {0};

static inline const spi_def_t *spi_get_def(
    const spi_if_t *spi)
{
    return spi->header.header.peripheral->storage;
}

int spi_init(
    if_header_t *iface)
{
    spi_if_t *spi = (spi_if_t *) iface;
    const spi_def_t *def = spi_get_def(spi);

    spi->header.get_min_baud_rate = spi_get_min_baud_rate;
    spi->header.configure = spi_configure;
    spi->header.release = spi_release;
    spi->header.transfer = spi_transfer;
    spi_interfaces[def->id] = spi;

    /* Sent while a transfer has no tx buffer */
    def->reg->ORC = 0xff;
    def->reg->INTENSET = SPIM_INTENSET_END_Msk;

    NVIC_ClearPendingIRQ(def->irqn);
    NVIC_SetPriority(def->irqn, SPI_IRQ_PRIORITY);
    NVIC_EnableIRQ(def->irqn);
    return 0;
}

static void spi_configure_out(
    const if_rs_t *rs,
    bool level)
{
    NRF_GPIO_Type *port;
    uint32_t mask;

    if (gpio_get_pin(rs, &port, &mask)) {
        gpio_set_value(port, mask, level);
        gpio_configure_out(port, mask);
    }
}

uint32_t spi_get_min_baud_rate(
    const if_spi_t *iface)
{
    return spi_frequencies[SPI_FREQUENCY_COUNT - 1].baud_rate;
}

int spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    spi_if_t *spi = (spi_if_t *) iface;
    NRF_SPIM_Type *reg = spi_get_def(spi)->reg;
    const if_rs_t *rscs = spi->header.header.rscs;
    /* The most significant bit first */
    uint32_t cf = SPIM_CONFIG_ORDER_MsbFirst << SPIM_CONFIG_ORDER_Pos;
    NRF_GPIO_Type *port;
    uint32_t mask;
    size_t i = 0;

    while (i < SPI_FREQUENCY_COUNT && spi_frequencies[i].baud_rate > config->max_baud_rate) {
        i++;
    }
    if (i == SPI_FREQUENCY_COUNT) {
        cf_error("Baud rate too low");
        return -1;
    }

    switch (config->mode) {
    case SPI_MODE_LEADING_HIGH:
        cf |= SPIM_CONFIG_CPOL_ActiveLow << SPIM_CONFIG_CPOL_Pos;
        break;

    case SPI_MODE_LEADING_LOW:
        break;

    case SPI_MODE_TRAILING_HIGH:
        cf |= (SPIM_CONFIG_CPOL_ActiveLow << SPIM_CONFIG_CPOL_Pos) |
              (SPIM_CONFIG_CPHA_Trailing << SPIM_CONFIG_CPHA_Pos);
        break;

    case SPI_MODE_TRAILING_LOW:
        cf |= SPIM_CONFIG_CPHA_Trailing << SPIM_CONFIG_CPHA_Pos;
        break;
    }

    if (spi_select_configure(&spi->select, config) < 0) {
        return -1;
    }

    /*
     * PSEL is written while the SPIM is disabled, and the pins have their idle levels before it is enabled (6.25.3,
     * page 412)
     */
    reg->ENABLE = SPIM_ENABLE_ENABLE_Disabled << SPIM_ENABLE_ENABLE_Pos;
    spi_configure_out(&rscs[SPI_ARG_PIN_SCK], (cf & SPIM_CONFIG_CPOL_Msk) != 0);
    spi_configure_out(&rscs[SPI_ARG_PIN_MOSI], false);
    /*
     * An SD card drives its output only after the first CMD0, and holds it low while busy: the pull-up makes an
     * undriven bus read 0xff, not busy
     */
    if (gpio_get_pin(&rscs[SPI_ARG_PIN_MISO], &port, &mask)) {
        gpio_configure_in(port, mask, GPIO_PIN_CNF_PULL_Pullup);
    }
    reg->PSEL.SCK = gpio_get_psel(&rscs[SPI_ARG_PIN_SCK]);
    reg->PSEL.MOSI = gpio_get_psel(&rscs[SPI_ARG_PIN_MOSI]);
    reg->PSEL.MISO = gpio_get_psel(&rscs[SPI_ARG_PIN_MISO]);
    reg->FREQUENCY = spi_frequencies[i].value;
    reg->CONFIG = cf;
    reg->ENABLE = SPIM_ENABLE_ENABLE_Enabled << SPIM_ENABLE_ENABLE_Pos;
    return 0;
}

void spi_release(
    if_spi_t *iface)
{
    spi_select_release(&((spi_if_t *) iface)->select);
}

/**
 * Returns whether the EasyDMA reaches a buffer: it reads RAM only, and a buffer in flash gives a fault or
 * damages RAM (4.6, page 47)
 */
static inline bool spi_is_ram(
    const uint8_t *buf)
{
    return ((uint32_t) buf & 0xe0000000) == 0x20000000;
}

/**
 * Transfers up to SPI_COUNT_MAX bytes between buffers in RAM, and waits for the end
 *
 * The SPIM sends ORC for a count of tx below that of rx, and drops what it receives for a count of rx below that of tx.
 */
static void spi_transfer_dma(
    spi_if_t *spi,
    const uint8_t *tx_buf,
    uint32_t tx_count,
    uint8_t *rx_buf,
    uint32_t rx_count)
{
    NRF_SPIM_Type *reg = spi_get_def(spi)->reg;

    reg->TXD.PTR = (uint32_t) tx_buf;
    reg->TXD.MAXCNT = tx_count;
    reg->RXD.PTR = (uint32_t) rx_buf;
    reg->RXD.MAXCNT = rx_count;

    spi->current_task = rtos_task_current();
    /* The tx buffer is complete in RAM before the EasyDMA reads it */
    __DSB();
    reg->TASKS_START = 1;

    /* Other drivers of the task notify RTOS_NOTIFY_DRIVER as well; only the end of the transfer clears current_task */
    do {
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, rtos_ms_to_ticks(1000));
    } while (spi->current_task != NULL);
}

/* Always 0: the SPIM has no event for an error */
int spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    spi_if_t *spi = (spi_if_t *) iface;
    const bool copy = tx_buf != NULL && !spi_is_ram(tx_buf);
    /* Without a buffer for either direction, the clock needs one: that of rx, so ORC is sent */
    const bool sink = tx_buf == NULL && rx_buf == NULL;
    const int count_max = (copy || sink) ? SPI_BOUNCE_SIZE : SPI_COUNT_MAX;
    int count;

    spi_select_begin(&spi->select, cs);
    for (; length > 0; length -= count) {
        count = (length < count_max) ? length : count_max;
        if (copy) {
            memcpy(spi->bounce, tx_buf, count);
        }
        spi_transfer_dma(
            spi,
            copy ? spi->bounce : tx_buf,
            tx_buf != NULL ? count : 0,
            sink ? spi->bounce : rx_buf,
            (sink || rx_buf != NULL) ? count : 0);
        if (tx_buf != NULL) {
            tx_buf += count;
        }
        if (rx_buf != NULL) {
            rx_buf += count;
        }
    }
    spi_select_end(&spi->select, cs);
    return 0;
}

/* END: the last byte is sent and received, and the EasyDMA is finished with both buffers (6.25.1, page 411) */
static void spi_irqhandler(
    spi_if_t *spi)
{
    NRF_SPIM_Type *reg = spi_get_def(spi)->reg;
    rtos_task_t *task;

    if (reg->EVENTS_END == 0) {
        return;
    }
    reg->EVENTS_END = 0;
    /* The read lets the clear before it reach the NVIC (6.1.8, page 104) */
    (void) reg->EVENTS_END;

    task = spi->current_task;
    if (task != NULL) {
        spi->current_task = NULL;
        rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
    }
}

void SPI0_SPIM0_SPIS0_TWI0_TWIM0_TWIS0_IRQHandler(
    void)
{
    spi_irqhandler(spi_interfaces[0]);
}

void SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler(
    void)
{
    spi_irqhandler(spi_interfaces[1]);
}

void SPI2_SPIM2_SPIS2_IRQHandler(
    void)
{
    spi_irqhandler(spi_interfaces[2]);
}
