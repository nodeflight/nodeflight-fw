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
#include "core/interface.h"
#include "core/interface_types.h"
#include "platform/stm32/peripheral/spi.h"
#include "platform/stm32/resource/gpio.h"
#include "platform/stm32/resource/dma.h"
#include "peripheral_index.h"

#include "stm32.h"

#include "core/log.h"

#include "integration/rtos.h"

#define SPI_IRQ_PRIORITY 5

static int spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config);

static void spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length);

static spi_if_t *spi_interfaces[PERIPHERAL_INDEX_SPI_UNITS] = {
    0
};

int spi_init(
    if_header_t *iface)
{
    spi_if_t *spi = (spi_if_t *) iface;
    spi->def = *((const spi_def_t *) spi->header.header.peripheral->storage);
    spi->header.configure = spi_configure;
    spi->header.transfer = spi_transfer;

    return 0;
}

static uint32_t spi_calc_baud_rate(
    const SPI_TypeDef *reg,
    uint32_t baudrate_hz)
{
    /*
     * SCK is the bus clock divided by 2 to 256. SPI1, 4, 5 and 6 are on APB2, SPI2 and 3 on APB1 (RM0431 rev 5,
     * 1.6.2 Table 1; RM0090 rev 23, 2.3 Table 1). SystemCoreClock is HCLK.
     */
    uint32_t current_baudrate = ((uintptr_t) reg >= APB2PERIPH_BASE)
        ? __LL_RCC_CALC_PCLK2_FREQ(SystemCoreClock, LL_RCC_GetAPB2Prescaler())
        : __LL_RCC_CALC_PCLK1_FREQ(SystemCoreClock, LL_RCC_GetAPB1Prescaler());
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

    LL_SPI_Disable(spi->def.reg);

    /* TODO: Enable transfer via DMA */

    LL_SPI_InitTypeDef spi_conf = {
        .TransferDirection = LL_SPI_FULL_DUPLEX,
        .Mode = LL_SPI_MODE_MASTER,
        .DataWidth = LL_SPI_DATAWIDTH_8BIT,
        .NSS = LL_SPI_NSS_SOFT,
        .BitOrder = LL_SPI_MSB_FIRST,
        .CRCCalculation = LL_SPI_CRCCALCULATION_DISABLE,
        .CRCPoly = 0x0000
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

    spi_interfaces[spi->def.id] = spi;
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

    LL_SPI_Enable(spi->def.reg);

    NVIC_ClearPendingIRQ(spi->def.IRQn);
    NVIC_SetPriority(spi->def.IRQn, SPI_IRQ_PRIORITY);
    NVIC_EnableIRQ(spi->def.IRQn);

    return 0;
}

void spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length)
{
    spi_if_t *spi = (spi_if_t *) iface;

    spi->current_task = rtos_task_current();

    /* Get to a defined state, flush input buffer */
    while (LL_SPI_IsActiveFlag_RXNE(spi->def.reg)) {
        LL_SPI_ReceiveData8(spi->def.reg);
    }

    spi->tx_ptr = tx_buf;
    spi->tx_left = length;
    spi->rx_ptr = rx_buf;
    spi->rx_left = length;

    LL_SPI_EnableIT_RXNE(spi->def.reg);
    LL_SPI_EnableIT_TXE(spi->def.reg);

    /* Other drivers of the task notify RTOS_NOTIFY_DRIVER as well; only the end of the transfer clears current_task */
    do {
        rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, 0, NULL, rtos_ms_to_ticks(1000));
    } while (spi->current_task != NULL);
}

volatile int spi1_tx_count, spi1_rx_count;
uint8_t *spi1_tx_ptr;
volatile uint8_t *spi1_rx_ptr;
/* set these global variables before enabling interrupts */

static void spi_notify(
    spi_if_t *spi)
{
    rtos_task_t *task = spi->current_task;

    if (task != NULL) {
        spi->current_task = NULL;
        rtos_task_notify_from_isr(task, RTOS_NOTIFY_DRIVER, 0);
    }
}

static void spi_irqhandler(
    SPI_TypeDef *reg,
    spi_if_t *spi)
{
    while (LL_SPI_IsActiveFlag_RXNE(reg)) {
        if (spi->rx_left == 0) {
            LL_SPI_DisableIT_RXNE(reg);
        } else {
            uint8_t rx_data = LL_SPI_ReceiveData8(reg);
            if (spi->rx_ptr != NULL) {
                *spi->rx_ptr = rx_data;
                spi->rx_ptr++;
            }
            spi->rx_left--;
        }
    }
    if (LL_SPI_IsActiveFlag_TXE(reg)) {
        if (spi->tx_left == 0) {
            LL_SPI_DisableIT_TXE(reg);
        } else {
            if (spi->tx_ptr != NULL) {
                LL_SPI_TransmitData8(reg, *spi->tx_ptr);
                spi->tx_ptr++;
            } else {
                LL_SPI_TransmitData8(reg, 0xff);
            }
            spi->tx_left--;
        }
    }
    if (spi->tx_left == 0 && spi->rx_left == 0) {
        LL_SPI_DisableIT_TXE(reg);
        LL_SPI_DisableIT_RXNE(reg);
        spi_notify(spi);
    }
}

/* *INDENT-OFF* */
#ifdef SPI1
void SPI1_IRQHandler(void) { spi_irqhandler(SPI1, spi_interfaces[0]); }
#endif
#ifdef SPI2
void SPI2_IRQHandler(void) { spi_irqhandler(SPI2, spi_interfaces[1]); }
#endif
#ifdef SPI3
void SPI3_IRQHandler(void) { spi_irqhandler(SPI3, spi_interfaces[2]); }
#endif
#ifdef SPI4
void SPI4_IRQHandler(void) { spi_irqhandler(SPI4, spi_interfaces[3]); }
#endif
#ifdef SPI5
void SPI5_IRQHandler(void) { spi_irqhandler(SPI5, spi_interfaces[4]); }
#endif
#ifdef SPI6
void SPI6_IRQHandler(void) { spi_irqhandler(SPI6, spi_interfaces[5]); }
#endif
/* *INDENT-ON* */
