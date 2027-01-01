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
#include "target/rp2350/peripheral/spi.h"
#include "target/rp2350/resource/gpio.h"
#include "target/rp2350/resource/dma.h"
#include "peripheral_index.h"

#include "integration/rtos.h"

#include "RP2350.h"
#include "hardware/resets.h"
#include "hardware/structs/spi.h"

#include <stdbool.h>
#include <stddef.h>

/* All pages are of the RP2350 datasheet, edition 2026-11-19 */

#define SPI_IRQ_PRIORITY 5

/* Entries of each FIFO (12.3, page 943) */
#define SPI_FIFO_DEPTH 8

/* SCK is clk_peri / (CPSDVSR * (1 + SCR)), CPSDVSR even (12.3.4.6.1, page 948) */
#define SPI_CPSDVSR_MIN 2
#define SPI_CPSDVSR_MAX 254
#define SPI_SCR_DIV_MAX 256

typedef struct spi_divider_s spi_divider_t;

struct spi_divider_s {
    uint8_t cpsdvsr;
    uint8_t scr;
};

static uint32_t spi_get_min_baud_rate(const if_spi_t *iface);

static int spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config);

static void spi_release(if_spi_t *iface);

static int spi_transfer_dma(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs);

static int spi_transfer_irq(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs);

static void spi_dma_irq(void *storage);

static spi_if_t *spi_interfaces[PERIPHERAL_INDEX_SPI_UNITS] = {0};

int spi_init(
    if_header_t *iface)
{
    spi_if_t *spi = (spi_if_t *) iface;
    if_rs_t *rscs = spi->header.header.rscs;
    dma_channel_t rx_dma;
    dma_channel_t tx_dma;
    bool has_rx_dma = dma_get_channel(&rscs[SPI_ARG_DMA_RX], &rx_dma);
    bool has_tx_dma = dma_get_channel(&rscs[SPI_ARG_DMA_TX], &tx_dma);

    /* Full duplex over DMA needs both channels: an RX channel alone has nothing to clock the bus */
    if (has_rx_dma != has_tx_dma) {
        cf_error("Need both dma or none");
        return -1;
    }

    spi->def = *((const spi_def_t *) spi->header.header.peripheral->storage);
    spi->header.get_min_baud_rate = spi_get_min_baud_rate;
    spi->header.configure = spi_configure;
    spi->header.release = spi_release;
    spi_interfaces[spi->def.id] = spi;

    reset_block_mask(spi->def.reset_bits);
    unreset_block_mask_wait_blocking(spi->def.reset_bits);

    if (has_rx_dma) {
        spi->mode.dma.rx = rx_dma;
        spi->mode.dma.tx = tx_dma;
        spi->mode.dma.tx_dummy = 0xff;
        dma_enable_irq(rx_dma, spi_dma_irq, spi);
        dma_enable_irq(tx_dma, spi_dma_irq, spi);
        spi->def.reg->dmacr = SPI_SSPDMACR_TXDMAE_BITS | SPI_SSPDMACR_RXDMAE_BITS;
        spi->def.reg->imsc = SPI_SSPIMSC_RORIM_BITS;

        spi->header.transfer = spi_transfer_dma;
    } else {
        /*
         * The receive interrupt comes at a FIFO half full or more, as SSPRXDMABREQ does (page 956), although page 959
         * says "or less". The timeout interrupt delivers fewer bytes
         */
        spi->def.reg->imsc = SPI_SSPIMSC_RXIM_BITS | SPI_SSPIMSC_RTIM_BITS;

        spi->header.transfer = spi_transfer_irq;
    }

    NVIC_ClearPendingIRQ(spi->def.IRQn);
    NVIC_SetPriority(spi->def.IRQn, SPI_IRQ_PRIORITY);
    NVIC_EnableIRQ(spi->def.IRQn);

    return 0;
}

/**
 * Finds the divider of the fastest SCK that is not above a baud rate
 *
 * @return false if the slowest one is above
 */
static bool spi_calc_divider(
    uint32_t max_baud_rate,
    spi_divider_t *divider)
{
    uint32_t best = UINT32_MAX;
    uint32_t cpsdvsr;
    uint32_t div;

    if (max_baud_rate == 0) {
        return false;
    }
    /* The smallest division that is slow enough. clk_peri runs at clk_sys (platform.c) */
    div = (SystemCoreClock - 1) / max_baud_rate + 1;

    for (cpsdvsr = SPI_CPSDVSR_MIN; cpsdvsr <= SPI_CPSDVSR_MAX && best != div; cpsdvsr += 2) {
        uint32_t scr_div = (div + cpsdvsr - 1) / cpsdvsr;
        if (scr_div <= SPI_SCR_DIV_MAX && cpsdvsr * scr_div < best) {
            best = cpsdvsr * scr_div;
            divider->cpsdvsr = cpsdvsr;
            divider->scr = scr_div - 1;
        }
    }
    return best != UINT32_MAX;
}

uint32_t spi_get_min_baud_rate(
    const if_spi_t *iface)
{
    /* Rounded up, as spi_calc_divider() takes no rate below the exact one */
    return (SystemCoreClock - 1) / (SPI_CPSDVSR_MAX * SPI_SCR_DIV_MAX) + 1;
}

int spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    spi_if_t *spi = (spi_if_t *) iface;
    spi_hw_t *reg = spi->def.reg;
    if_rs_t *rscs = spi->header.header.rscs;
    spi_divider_t divider;
    /* Motorola frame format, 8 bits, which has the most significant bit first (pages 948 and 957) */
    uint32_t cr0 = 7 << SPI_SSPCR0_DSS_LSB;

    if (!spi_calc_divider(config->max_baud_rate, &divider)) {
        cf_error("Baud rate too low");
        return -1;
    }
    cr0 |= (uint32_t) divider.scr << SPI_SSPCR0_SCR_LSB;

    /* SPO is the idle level of SCK, SPH set samples at the second edge (12.3.4.9, page 949) */
    switch (config->mode) {
    case SPI_MODE_LEADING_HIGH:
        cr0 |= SPI_SSPCR0_SPO_BITS;
        break;

    case SPI_MODE_LEADING_LOW:
        break;

    case SPI_MODE_TRAILING_HIGH:
        cr0 |= SPI_SSPCR0_SPO_BITS | SPI_SSPCR0_SPH_BITS;
        break;

    case SPI_MODE_TRAILING_LOW:
        cr0 |= SPI_SSPCR0_SPH_BITS;
        break;
    }

    if (spi_select_configure(&spi->select, config) < 0) {
        return -1;
    }

    /* Master mode, the reset value; changed only while disabled (12.3.4.2, page 946) */
    reg->cr1 = 0;
    reg->cpsr = divider.cpsdvsr;
    reg->cr0 = cr0;
    reg->cr1 = SPI_SSPCR1_SSE_BITS;

    /* After the enable, so SCK has its idle level when the pin connects to it */
    gpio_configure_alternative(&rscs[SPI_ARG_PIN_SCK], GPIO_PAD_PULL_NONE, 0);
    gpio_configure_alternative(&rscs[SPI_ARG_PIN_MOSI], GPIO_PAD_PULL_NONE, 0);
    /*
     * MISO floats while no device drives it and keeps its last level. An SD card wakes up in SD bus mode, drives DO
     * only after the first CMD0 has selected SPI mode, and holds DO low while busy (SanDisk SD Card Product Manual
     * v2.2, 5.2 and 5.5). The pull-up makes an undriven bus read 0xff, not busy
     */
    gpio_configure_alternative(&rscs[SPI_ARG_PIN_MISO], GPIO_PAD_PULL_UP, 0);

    return 0;
}

void spi_release(
    if_spi_t *iface)
{
    spi_select_release(&((spi_if_t *) iface)->select);
}

/**
 * Waits until the interrupt has ended the transfer that the calling task started, and the last bit is out: the chip
 * select rises next
 */
static inline void spi_wait_done(
    spi_if_t *spi)
{
    /* Other drivers of the task notify RTOS_NOTIFY_DRIVER as well; only the end of the transfer clears current_task */
    do {
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, rtos_ms_to_ticks(1000));
    } while (spi->current_task != NULL);

    /* The last byte is received by now, so at most the end of its frame is left, or the TX FIFO after an error */
    while (spi->def.reg->sr & SPI_SSPSR_BSY_BITS) {
    }
}

static void spi_notify(
    spi_if_t *spi)
{
    rtos_task_t *task = spi->current_task;

    if (task != NULL) {
        spi->current_task = NULL;
        rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
    }
}

/* The DMA reads the flash through the XIP window and reaches all of the SRAM, so the buffers can be anywhere */
static inline int spi_exchange_dma(
    spi_if_t *spi,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length)
{
    spi_hw_t *reg = spi->def.reg;
    dma_channel_t rx = spi->mode.dma.rx;
    dma_channel_t tx = spi->mode.dma.tx;
    /* Without a buffer the channel stays on its dummy byte */
    uint32_t rx_addr = (uint32_t) (rx_buf != NULL ? rx_buf : &spi->mode.dma.rx_dummy);
    uint32_t tx_addr = (uint32_t) (tx_buf != NULL ? tx_buf : &spi->mode.dma.tx_dummy);
    /*
     * RX before TX: an RX request served late overruns the receiver, a TX request served late only stretches the clock
     * between frames
     */
    uint32_t rx_flags = DMA_HIGH_PRIORITY | (rx_buf != NULL ? DMA_INCR_WRITE : 0);
    uint32_t tx_flags = DMA_ERROR_IRQ_ONLY | (tx_buf != NULL ? DMA_INCR_READ : 0);

    /* Bytes that a failed transfer left behind */
    if (reg->sr & SPI_SSPSR_RNE_BITS) {
        while (reg->sr & SPI_SSPSR_RNE_BITS) {
            (void) reg->dr;
        }
        dma_clear_requests(rx);
    }

    while (length > 0) {
        uint32_t count = (uint32_t) length > DMA_MAX_COUNT ? DMA_MAX_COUNT : (uint32_t) length;

        spi->mode.dma.failed = false;
        spi->current_task = rtos_task_current();

        /*
         * The stores of the caller's tx buffer complete before the channels start: Armv8-M does not order normal and
         * device accesses without a barrier
         */
        __DSB();
        dma_start(rx, rx_flags, (uint32_t) &reg->dr, rx_addr, count);
        dma_start(tx, tx_flags, tx_addr, (uint32_t) &reg->dr, count);

        spi_wait_done(spi);
        if (spi->mode.dma.failed) {
            return -1;
        }

        rx_addr += rx_buf != NULL ? count : 0;
        tx_addr += tx_buf != NULL ? count : 0;
        length -= count;
    }
    return 0;
}

int spi_transfer_dma(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    spi_if_t *spi = (spi_if_t *) iface;
    int status;

    spi_select_begin(&spi->select, cs);
    status = spi_exchange_dma(spi, tx_buf, rx_buf, length);
    spi_select_end(&spi->select, cs);
    return status;
}

static inline int spi_exchange_irq(
    spi_if_t *spi,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length)
{
    spi->mode.irq.tx_ptr = tx_buf;
    spi->mode.irq.tx_left = length;
    spi->mode.irq.rx_ptr = rx_buf;
    spi->mode.irq.rx_left = length;
    rtos_compiler_barrier();
    spi->current_task = rtos_task_current();

    /* The handler writes the first bytes too, so only it accesses the FIFOs */
    NVIC_SetPendingIRQ(spi->def.IRQn);

    spi_wait_done(spi);
    return 0;
}

int spi_transfer_irq(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    spi_if_t *spi = (spi_if_t *) iface;
    int status;

    spi_select_begin(&spi->select, cs);
    status = spi_exchange_irq(spi, tx_buf, rx_buf, length);
    spi_select_end(&spi->select, cs);
    return status;
}

/*
 * Ends a transfer that cannot complete. Both channels stop: a TX channel alone clocks the bus with no reader, an RX
 * channel alone waits for bytes that do not come. The data of the transfer is lost
 */
static void spi_dma_fail(
    spi_if_t *spi)
{
    dma_abort_pair(spi->mode.dma.rx, spi->mode.dma.tx);
    spi->mode.dma.failed = true;
    spi_notify(spi);
}

/* The end of the RX channel, or a bus error of one of the channels */
void spi_dma_irq(
    void *storage)
{
    spi_if_t *spi = storage;

    if (dma_has_error(spi->mode.dma.rx) || dma_has_error(spi->mode.dma.tx)) {
        spi_dma_fail(spi);
    } else {
        spi_notify(spi);
    }
}

/*
 * Moves the bytes of a transfer in IRQ mode. Each byte sent brings one received, so with at most SPI_FIFO_DEPTH bytes in
 * the SPI, neither FIFO overruns, however late the interrupt comes. The timeout is cleared before the FIFO is emptied,
 * so the one of a later byte is not lost
 */
static inline void spi_irq_transfer(
    spi_if_t *spi)
{
    spi_hw_t *reg = spi->def.reg;
    const uint8_t *tx_ptr = spi->mode.irq.tx_ptr;
    uint8_t *rx_ptr = spi->mode.irq.rx_ptr;
    int tx_left = spi->mode.irq.tx_left;
    int rx_left = spi->mode.irq.rx_left;

    reg->icr = SPI_SSPICR_RTIC_BITS;

    while (rx_left > 0 && (reg->sr & SPI_SSPSR_RNE_BITS)) {
        uint8_t data = reg->dr;
        if (rx_ptr != NULL) {
            *rx_ptr++ = data;
        }
        rx_left--;
    }
    while (tx_left > 0 && rx_left - tx_left < SPI_FIFO_DEPTH) {
        reg->dr = tx_ptr != NULL ? *tx_ptr++ : 0xff;
        tx_left--;
    }

    spi->mode.irq.tx_ptr = tx_ptr;
    spi->mode.irq.rx_ptr = rx_ptr;
    spi->mode.irq.tx_left = tx_left;
    spi->mode.irq.rx_left = rx_left;

    if (rx_left == 0) {
        rtos_compiler_barrier();
        spi_notify(spi);
    }
}

static inline void spi_irqhandler(
    spi_if_t *spi)
{
    if (spi->header.transfer == spi_transfer_dma) {
        /*
         * An overrun of the RX FIFO, possible at a high baud rate while the DMA stalls on a tx buffer in flash: a byte
         * is lost, and the RX channel would wait for it forever
         */
        spi->def.reg->icr = SPI_SSPICR_RORIC_BITS;
        spi_dma_fail(spi);
    } else {
        spi_irq_transfer(spi);
    }
}

void SPI0_IRQ_Handler(
    void)
{
    spi_irqhandler(spi_interfaces[0]);
}

void SPI1_IRQ_Handler(
    void)
{
    spi_irqhandler(spi_interfaces[1]);
}
