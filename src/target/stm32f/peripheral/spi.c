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
#include "target/stm32f/peripheral/spi.h"
#include "target/stm32f/resource/gpio.h"
#include "target/stm32f/resource/dma.h"
#include "peripheral_index.h"

#include "stm32.h"

#include "core/log.h"

#include "integration/rtos.h"

#define SPI_IRQ_PRIORITY 5

/* The largest divider of SCK (BR in SPI_CR1) */
#define SPI_DIVIDER_MAX 256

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

static void spi_dma_rx_done_irq(
    const dma_stream_def_t *def,
    void *storage);

static void spi_dma_error_irq(
    const dma_stream_def_t *def,
    void *storage);

static spi_if_t *spi_interfaces[PERIPHERAL_INDEX_SPI_UNITS] = {0};

/**
 * Configures a stream between the data register and memory; spi_transfer_dma() sets address and length per transfer
 */
static void spi_dma_init(
    spi_if_t *spi,
    const dma_stream_def_t *dma,
    const if_rs_t *rs,
    uint32_t direction,
    uint32_t priority)
{
    LL_DMA_Init(
        dma->reg,
        dma->stream,
        &(LL_DMA_InitTypeDef) {
            .PeriphOrM2MSrcAddress = LL_SPI_DMA_GetRegAddr(spi->def.reg),
            .MemoryOrM2MDstAddress = 0,
            .Direction = direction,
            .Mode = LL_DMA_MODE_NORMAL,
            .PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT,
            .MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT,
            .PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE,
            .MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE,
            .NbData = 0,
            .Channel = rs->opt->attr << DMA_SxCR_CHSEL_Pos,
            .Priority = priority,
            /* Direct mode: both sides move a byte per request, the FIFO would only add latency */
            .FIFOMode = LL_DMA_FIFOMODE_DISABLE,
            .FIFOThreshold = LL_DMA_FIFOTHRESHOLD_1_4,
            .MemBurst = LL_DMA_MBURST_SINGLE,
            .PeriphBurst = LL_DMA_PBURST_SINGLE,
        });

    dma_enable_irq(dma, SPI_IRQ_PRIORITY, spi);
    dma_set_transfer_error_cb(dma, spi_dma_error_irq);
}

int spi_init(
    if_header_t *iface)
{
    spi_if_t *spi = (spi_if_t *) iface;
    if_rs_t *rscs = spi->header.header.rscs;
    const dma_stream_def_t *rx_dma = dma_get(&rscs[SPI_ARG_DMA_RX]);
    const dma_stream_def_t *tx_dma = dma_get(&rscs[SPI_ARG_DMA_TX]);

    /* Full duplex over DMA needs both streams: an RX stream alone has nothing to clock the bus */
    if ((rx_dma == NULL) != (tx_dma == NULL)) {
        cf_error("Need both dma or none");
        return -1;
    }

    spi->def = *((const spi_def_t *) spi->header.header.peripheral->storage);
    spi->header.get_min_baud_rate = spi_get_min_baud_rate;
    spi->header.configure = spi_configure;
    spi->header.release = spi_release;

    if (rx_dma != NULL) {
        spi->mode.dma.rx = rx_dma;
        spi->mode.dma.tx = tx_dma;
        spi->mode.dma.tx_dummy = 0xff;

        /*
         * RX above TX: an RX request served late overruns the receiver (OVR), a TX request served late only stretches
         * the clock between frames
         */
        spi_dma_init(spi, rx_dma, &rscs[SPI_ARG_DMA_RX], LL_DMA_DIRECTION_PERIPH_TO_MEMORY, LL_DMA_PRIORITY_HIGH);
        spi_dma_init(spi, tx_dma, &rscs[SPI_ARG_DMA_TX], LL_DMA_DIRECTION_MEMORY_TO_PERIPH, LL_DMA_PRIORITY_MEDIUM);
        dma_set_transfer_complete_cb(rx_dma, spi_dma_rx_done_irq);

        spi->header.transfer = spi_transfer_dma;
    } else {
        spi->header.transfer = spi_transfer_irq;
    }

    /* Moves the bytes without DMA; with DMA, it reports an overrun only */
    spi_interfaces[spi->def.id] = spi;
    NVIC_ClearPendingIRQ(spi->def.IRQn);
    NVIC_SetPriority(spi->def.IRQn, SPI_IRQ_PRIORITY);
    NVIC_EnableIRQ(spi->def.IRQn);

    return 0;
}

/**
 * Returns the clock of the bus that the unit is on, which SCK divides by 2 to 256
 */
static uint32_t spi_get_bus_clock(
    const SPI_TypeDef *reg)
{
    /*
     * SPI1, 4, 5 and 6 are on APB2, SPI2 and 3 on APB1 (RM0431 rev 5, 1.6.2 Table 1; RM0090 rev 23, 2.3 Table 1).
     * SystemCoreClock is HCLK.
     */
    return ((uintptr_t) reg >= APB2PERIPH_BASE) ? __LL_RCC_CALC_PCLK2_FREQ(SystemCoreClock, LL_RCC_GetAPB2Prescaler())
                                                : __LL_RCC_CALC_PCLK1_FREQ(SystemCoreClock, LL_RCC_GetAPB1Prescaler());
}

uint32_t spi_get_min_baud_rate(
    const if_spi_t *iface)
{
    return spi_get_bus_clock(((const spi_if_t *) iface)->def.reg) / SPI_DIVIDER_MAX;
}

static uint32_t spi_calc_baud_rate(
    const SPI_TypeDef *reg,
    uint32_t baudrate_hz)
{
    uint32_t current_baudrate = spi_get_bus_clock(reg);
    uint32_t idx = 0;
    current_baudrate >>= 1;
    while (current_baudrate > baudrate_hz && idx < 7) {
        idx++;
        current_baudrate >>= 1;
    }
    /* BR in CR1 is the exponent of the divider minus 1 */
    return idx << SPI_CR1_BR_Pos;
}

int spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    spi_if_t *spi = (spi_if_t *) iface;
    if_rs_t *rscs = spi->header.header.rscs;

    if (config->max_baud_rate < spi_get_min_baud_rate(iface)) {
        cf_error("Baud rate too low");
        return -1;
    }
    if (spi_select_configure(&spi->select, config) < 0) {
        return -1;
    }

    LL_SPI_Disable(spi->def.reg);

    LL_SPI_InitTypeDef spi_conf = {
        .TransferDirection = LL_SPI_FULL_DUPLEX,
        .Mode = LL_SPI_MODE_MASTER,
        .DataWidth = LL_SPI_DATAWIDTH_8BIT,
        .NSS = LL_SPI_NSS_SOFT,
        .BitOrder = LL_SPI_MSB_FIRST,
        .CRCCalculation = LL_SPI_CRCCALCULATION_DISABLE,
        .CRCPoly = 0x0000,
    };

    spi_conf.BaudRate = spi_calc_baud_rate(spi->def.reg, config->max_baud_rate);

    switch (config->mode) {
    case SPI_MODE_LEADING_HIGH:
        spi_conf.ClockPolarity = LL_SPI_POLARITY_HIGH;
        spi_conf.ClockPhase = LL_SPI_PHASE_1EDGE;
        break;

    case SPI_MODE_LEADING_LOW:
        spi_conf.ClockPolarity = LL_SPI_POLARITY_LOW;
        spi_conf.ClockPhase = LL_SPI_PHASE_1EDGE;
        break;

    case SPI_MODE_TRAILING_HIGH:
        spi_conf.ClockPolarity = LL_SPI_POLARITY_HIGH;
        spi_conf.ClockPhase = LL_SPI_PHASE_2EDGE;
        break;

    case SPI_MODE_TRAILING_LOW:
        spi_conf.ClockPolarity = LL_SPI_POLARITY_LOW;
        spi_conf.ClockPhase = LL_SPI_PHASE_2EDGE;
        break;
    }

    LL_SPI_Init(spi->def.reg, &spi_conf);
    /* Receive in 8 bit blocks. The SPI of the F4 has no FIFO and no FRXTH: RXNE is set per frame. */
#if defined(SPI_CR2_FRXTH)
    LL_SPI_SetRxFIFOThreshold(spi->def.reg, LL_SPI_RX_FIFO_TH_QUARTER);
#endif

    gpio_configure_alternative(&rscs[SPI_ARG_PIN_SCK], LL_GPIO_PULL_NO);
    gpio_configure_alternative(&rscs[SPI_ARG_PIN_MOSI], LL_GPIO_PULL_NO);
    /*
     * MISO floats while no device drives it and keeps its last level. An SD card wakes up in SD bus mode, drives DO
     * only after the first CMD0 has selected SPI mode, and holds DO low while busy (SanDisk SD Card Product Manual
     * v2.2, 5.2 and 5.5). The pull-up makes an undriven bus read 0xff, not busy; the manual requires one of 10 to
     * 100 kOhm on DAT (3.4.3 Table 3-5), the internal one is 30 to 50 kOhm (DS11853 rev 10, Table 61).
     */
    gpio_configure_alternative(&rscs[SPI_ARG_PIN_MISO], LL_GPIO_PULL_UP);

    /* SPE stays set between transfers, also over DMA: the DMA requests start and end each transfer */
    LL_SPI_Enable(spi->def.reg);

    return 0;
}

void spi_release(
    if_spi_t *iface)
{
    spi_select_release(&((spi_if_t *) iface)->select);
}

/**
 * Drops the bytes left in the receive buffer by an earlier transfer
 */
static inline void spi_flush_rx(
    SPI_TypeDef *reg)
{
    while (LL_SPI_IsActiveFlag_RXNE(reg)) {
        LL_SPI_ReceiveData8(reg);
    }
}

/**
 * Leaves the bus idle and the receiver without an overrun, after a transfer that ended early
 *
 * The transmitter still holds bytes, and the chip select rises next: the order of the flags is that of
 * RM0090 rev 23, 28.3.8, page 889, and RM0431 rev 5, page 967.
 */
static void spi_recover(
    SPI_TypeDef *reg)
{
#if defined(SPI_SR_FTLVL)
    while (LL_SPI_GetTxFIFOLevel(reg) != LL_SPI_TX_FIFO_EMPTY) {
    }
#else
    while (!LL_SPI_IsActiveFlag_TXE(reg)) {
    }
#endif
    while (LL_SPI_IsActiveFlag_BSY(reg)) {
    }
    LL_SPI_ClearFlag_OVR(reg);
}

/**
 * Waits for the end of the transfer that the calling task started
 */
static inline void spi_wait_done(
    spi_if_t *spi)
{
    /* Other drivers of the task notify RTOS_NOTIFY_DRIVER as well; only the end of the transfer clears current_task */
    do {
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, rtos_ms_to_ticks(1000));
    } while (spi->current_task != NULL);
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

/*
 * The buffers of the callers are on the task stack or in the heap: in SRAM on the F4, in DTCM, SRAM1 or SRAM2 on the
 * F7. The DMA reaches these, DTCM through the AHBS port of the core (RM0431 rev 5, 2.1.6 and 2.1.8, pages 66-67), but
 * on the F4 neither the CCM RAM, which holds nothing, nor the flash (RM0090 rev 23, 2.1.4, page 63): a tx buffer in
 * flash ends the transfer with a DMA error there. On the F7 the MPU keeps the SRAM out of the D-cache
 * (f7/platform.c), so the buffers need no cache maintenance.
 */
static inline int spi_exchange_dma(
    spi_if_t *spi,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length)
{
    SPI_TypeDef *reg = spi->def.reg;
    const dma_stream_def_t *rx = spi->mode.dma.rx;
    const dma_stream_def_t *tx = spi->mode.dma.tx;
    /* Without a buffer the stream stays on its dummy byte */
    uint32_t rx_addr = (uint32_t) (rx_buf != NULL ? rx_buf : &spi->mode.dma.rx_dummy);
    uint32_t tx_addr = (uint32_t) (tx_buf != NULL ? tx_buf : &spi->mode.dma.tx_dummy);
    uint32_t rx_step = rx_buf != NULL ? 1 : 0;
    uint32_t tx_step = tx_buf != NULL ? 1 : 0;

    spi_flush_rx(reg);

    LL_DMA_SetMemoryIncMode(rx->reg, rx->stream, rx_step ? LL_DMA_MEMORY_INCREMENT : LL_DMA_MEMORY_NOINCREMENT);
    LL_DMA_SetMemoryIncMode(tx->reg, tx->stream, tx_step ? LL_DMA_MEMORY_INCREMENT : LL_DMA_MEMORY_NOINCREMENT);

    while (length > 0) {
        /* NDTR counts 16 bits */
        uint16_t count = length > UINT16_MAX ? UINT16_MAX : (uint16_t) length;

        LL_DMA_SetMemoryAddress(rx->reg, rx->stream, rx_addr);
        LL_DMA_SetDataLength(rx->reg, rx->stream, count);
        LL_DMA_SetMemoryAddress(tx->reg, tx->stream, tx_addr);
        LL_DMA_SetDataLength(tx->reg, tx->stream, count);
        /* The TX stream raises no interrupt at its end, so its flags of the last transfer are still set */
        dma_clear_flags(rx);
        dma_clear_flags(tx);

        spi->failed = false;
        spi->current_task = rtos_task_current();

        /*
         * The stores of the caller's tx buffer complete before the streams start: the Cortex-M7 may still hold them
         * in its store buffer when the device writes below reach the DMA, which then reads the old bytes (PM0253 rev
         * 6, 2.3.4, page 36: no order between normal and device accesses without a barrier)
         */
        __DSB();

        /*
         * Start order of RM0431 rev 5, page 969, with SPE already set: RXDMAEN, the streams, TXDMAEN. The first TX
         * request follows TXDMAEN, as TXE is set. ERRIE: the RX stream would wait forever for a byte lost in an overrun
         */
        SET_BIT(reg->CR2, SPI_CR2_RXDMAEN | SPI_CR2_ERRIE);
        LL_DMA_EnableStream(rx->reg, rx->stream);
        LL_DMA_EnableStream(tx->reg, tx->stream);
        LL_SPI_EnableDMAReq_TX(reg);

        spi_wait_done(spi);

        /*
         * After an error the interrupt handler disables the streams; a stream stays enabled until its current access
         * ends, and may not be set up before (DMA_SxCR, RM0090 rev 23 page 333; RM0431 rev 5 page 251)
         */
        while (LL_DMA_IsEnabledStream(rx->reg, rx->stream) || LL_DMA_IsEnabledStream(tx->reg, tx->stream)) {
        }
        /*
         * The end of a DMA transfer waits for BSY low before the bus is released (RM0090 rev 23, page 890; RM0431 rev
         * 5, page 968): the chip select rises next
         */
        while (LL_SPI_IsActiveFlag_BSY(reg)) {
        }
        CLEAR_BIT(reg->CR2, SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN | SPI_CR2_ERRIE);
        if (spi->failed) {
            spi_recover(reg);
            return -1;
        }

        rx_addr += rx_step * count;
        tx_addr += tx_step * count;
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
    spi->failed = false;
    spi->current_task = rtos_task_current();

    spi_flush_rx(spi->def.reg);

    spi->mode.irq.tx_ptr = tx_buf;
    spi->mode.irq.tx_left = length;
    spi->mode.irq.rx_ptr = rx_buf;
    spi->mode.irq.rx_left = length;

    LL_SPI_EnableIT_RXNE(spi->def.reg);
    LL_SPI_EnableIT_TXE(spi->def.reg);

    spi_wait_done(spi);
    if (spi->failed) {
        spi_recover(spi->def.reg);
        return -1;
    }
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

void spi_dma_rx_done_irq(
    const dma_stream_def_t *def,
    void *storage)
{
    spi_notify(storage);
}

/*
 * Ends a transfer that cannot complete. Both streams stop: a TX stream alone clocks the bus with no reader, an RX
 * stream alone waits for bytes that do not come. The data of the transfer is lost
 */
static void spi_dma_fail(
    spi_if_t *spi)
{
    LL_DMA_DisableStream(spi->mode.dma.rx->reg, spi->mode.dma.rx->stream);
    LL_DMA_DisableStream(spi->mode.dma.tx->reg, spi->mode.dma.tx->stream);
    spi->failed = true;
    spi_notify(spi);
}

/* The hardware has disabled the stream with the error */
void spi_dma_error_irq(
    const dma_stream_def_t *def,
    void *storage)
{
    spi_dma_fail(storage);
}

/*
 * A handler that comes late loses a byte (OVR), and the count of received bytes would never reach 0. A read of SR after
 * one of DR clears OVR, so each value of SR is checked
 */
static inline void spi_irq_transfer(
    SPI_TypeDef *reg,
    spi_if_t *spi)
{
    uint32_t sr;

    while ((sr = reg->SR) & (SPI_SR_RXNE | SPI_SR_OVR)) {
        if (sr & SPI_SR_OVR) {
            CLEAR_BIT(reg->CR2, SPI_CR2_TXEIE | SPI_CR2_RXNEIE);
            spi->failed = true;
            spi_notify(spi);
            return;
        }
        if (spi->mode.irq.rx_left == 0) {
            LL_SPI_DisableIT_RXNE(reg);
        } else {
            uint8_t rx_data = LL_SPI_ReceiveData8(reg);
            if (spi->mode.irq.rx_ptr != NULL) {
                *spi->mode.irq.rx_ptr = rx_data;
                spi->mode.irq.rx_ptr++;
            }
            spi->mode.irq.rx_left--;
        }
    }
    if (sr & SPI_SR_TXE) {
        if (spi->mode.irq.tx_left == 0) {
            LL_SPI_DisableIT_TXE(reg);
        } else {
            if (spi->mode.irq.tx_ptr != NULL) {
                LL_SPI_TransmitData8(reg, *spi->mode.irq.tx_ptr);
                spi->mode.irq.tx_ptr++;
            } else {
                LL_SPI_TransmitData8(reg, 0xff);
            }
            spi->mode.irq.tx_left--;
        }
    }
    if (spi->mode.irq.tx_left == 0 && spi->mode.irq.rx_left == 0) {
        LL_SPI_DisableIT_TXE(reg);
        LL_SPI_DisableIT_RXNE(reg);
        spi_notify(spi);
    }
}

static inline void spi_irqhandler(
    SPI_TypeDef *reg,
    spi_if_t *spi)
{
    if (spi->header.transfer == spi_transfer_dma) {
        /* OVR stays set until spi_recover() */
        CLEAR_BIT(reg->CR2, SPI_CR2_ERRIE);
        spi_dma_fail(spi);
    } else {
        spi_irq_transfer(reg, spi);
    }
}

/* *INDENT-OFF* */
#ifdef SPI1
void SPI1_IRQHandler(
    void)
{
    spi_irqhandler(SPI1, spi_interfaces[0]);
}
#endif
#ifdef SPI2
void SPI2_IRQHandler(
    void)
{
    spi_irqhandler(SPI2, spi_interfaces[1]);
}
#endif
#ifdef SPI3
void SPI3_IRQHandler(
    void)
{
    spi_irqhandler(SPI3, spi_interfaces[2]);
}
#endif
#ifdef SPI4
void SPI4_IRQHandler(
    void)
{
    spi_irqhandler(SPI4, spi_interfaces[3]);
}
#endif
#ifdef SPI5
void SPI5_IRQHandler(
    void)
{
    spi_irqhandler(SPI5, spi_interfaces[4]);
}
#endif
#ifdef SPI6
void SPI6_IRQHandler(
    void)
{
    spi_irqhandler(SPI6, spi_interfaces[5]);
}
#endif
/* *INDENT-ON* */
