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

#include "core/config.h"
#include "core/peripheral.h"
#include "core/interface.h"
#include "core/interface_types.h"
#include "integration/rtos.h"
#include "platform/nrf52/peripheral/gpio.h"
#include "platform/nrf52/resource/gpio.h"

#include "nrf.h"

/* All pages are of the nRF52840 Product Specification v1.7 */

/* Above uart.c and USB, and in the range that may call the FromISR functions, see FreeRTOSConfig.h */
#define GPIO_EDGE_IRQ_PRIORITY 3

/* The channels of the GPIOTE (6.10, page 160) */
#define GPIO_EDGE_NUM_CHANNELS 8
#define GPIO_EDGE_CHANNEL_MASK ((1UL << GPIO_EDGE_NUM_CHANNELS) - 1)

/* The fields of CONFIG that tell which pin a channel reports: PORT lies above PSEL, as in a PSEL register */
#define GPIO_EDGE_PIN_MASK (GPIOTE_CONFIG_MODE_Msk | GPIOTE_CONFIG_PSEL_Msk | GPIOTE_CONFIG_PORT_Msk)
#define GPIO_EDGE_CONFIG(_psel) \
    ((GPIOTE_CONFIG_MODE_Event << GPIOTE_CONFIG_MODE_Pos) | ((_psel) << GPIOTE_CONFIG_PSEL_Pos))

typedef struct gpio_edge_state_s gpio_edge_state_t;

struct gpio_edge_state_s {
    void (*callback)(void *storage);
    void *storage;
};

static int gpio_if_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config);

static void gpio_if_set_value(
    if_gpio_t *iface,
    bool value);

static bool gpio_if_get_value(if_gpio_t *iface);

/* By channel, valid while its interrupt is enabled. CONFIG of the channel holds its pin, and whether it is free */
static gpio_edge_state_t gpio_edge_state[GPIO_EDGE_NUM_CHANNELS];

static const uint8_t gpio_pull[] = {
    [GPIO_PULL_NONE] = GPIO_PIN_CNF_PULL_Disabled,
    [GPIO_PULL_UP] = GPIO_PIN_CNF_PULL_Pullup,
    [GPIO_PULL_DOWN] = GPIO_PIN_CNF_PULL_Pulldown,
};

static const uint8_t gpio_polarity[] = {
    [GPIO_EDGE_RISING] = GPIOTE_CONFIG_POLARITY_LoToHi,
    [GPIO_EDGE_FALLING] = GPIOTE_CONFIG_POLARITY_HiToLo,
    [GPIO_EDGE_BOTH] = GPIOTE_CONFIG_POLARITY_Toggle,
};

int gpio_init(
    if_header_t *iface)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;

    gpio->header.configure = gpio_if_configure;
    gpio->header.set_value = gpio_if_set_value;
    gpio->header.get_value = gpio_if_get_value;

    if (!gpio_get_pin(&gpio->header.header.rscs[GPIO_ARG_PIN], &gpio->port, &gpio->mask)) {
        return -1;
    }
    return 0;
}

/**
 * Finds the first channel whose CONFIG has the value in the bits of the mask
 *
 * @return the channel, or GPIO_EDGE_NUM_CHANNELS
 */
static uint32_t gpio_edge_find(
    uint32_t mask,
    uint32_t value)
{
    uint32_t channel;
    for (channel = 0; channel < GPIO_EDGE_NUM_CHANNELS; channel++) {
        if ((NRF_GPIOTE->CONFIG[channel] & mask) == value) {
            break;
        }
    }
    return channel;
}

/**
 * Gives a pin its channel, or a free one, without events: a pin is assigned to one channel at a time (6.10.3, page
 * 162)
 *
 * @param config GPIO_EDGE_CONFIG() of the pin. Polarity 0 is None
 * @return the channel, or GPIO_EDGE_NUM_CHANNELS if all belong to other pins
 */
static uint32_t gpio_edge_claim(
    uint32_t config)
{
    uint32_t channel;

    /* Between the search and the write, another task could take the same channel */
    rtos_critical_enter();
    channel = gpio_edge_find(GPIO_EDGE_PIN_MASK, config);
    if (channel == GPIO_EDGE_NUM_CHANNELS) {
        channel = gpio_edge_find(GPIOTE_CONFIG_MODE_Msk, GPIOTE_CONFIG_MODE_Disabled << GPIOTE_CONFIG_MODE_Pos);
    }
    if (channel != GPIO_EDGE_NUM_CHANNELS) {
        NRF_GPIOTE->INTENCLR = 1UL << channel;
        NRF_GPIOTE->CONFIG[channel] = config;
    }
    rtos_critical_exit();
    return channel;
}

/* Frees the channel of a pin, if it has one. The pin follows its PIN_CNF again (6.10.3, page 161) */
static void gpio_edge_release(
    uint32_t config)
{
    uint32_t channel = gpio_edge_find(GPIO_EDGE_PIN_MASK, config);

    if (channel != GPIO_EDGE_NUM_CHANNELS) {
        /* The interrupt first: a channel that is free can get another pin at once */
        NRF_GPIOTE->INTENCLR = 1UL << channel;
        NRF_GPIOTE->CONFIG[channel] = GPIOTE_CONFIG_MODE_Disabled << GPIOTE_CONFIG_MODE_Pos;
    }
}

int gpio_if_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;
    uint32_t edge_config = GPIO_EDGE_CONFIG(gpio_get_psel(&gpio->header.header.rscs[GPIO_ARG_PIN]));
    uint32_t channel;

    switch (config->mode) {
    case GPIO_MODE_OUT:
        gpio_edge_release(edge_config);
        gpio_configure_out(gpio->port, gpio->mask);
        break;

    case GPIO_MODE_IN:
        gpio_edge_release(edge_config);
        gpio_configure_in(gpio->port, gpio->mask, gpio_pull[config->u.in.pull]);
        break;

    case GPIO_MODE_IN_EDGE:
        /* Before the pin changes, so it keeps its mode on failure */
        channel = gpio_edge_claim(edge_config);
        if (channel == GPIO_EDGE_NUM_CHANNELS) {
            cf_error("Edge inputs >%d", GPIO_EDGE_NUM_CHANNELS);
            return -1;
        }

        gpio_configure_in(gpio->port, gpio->mask, gpio_pull[config->u.in_edge.pull]);

        gpio_edge_state[channel].callback = config->u.in_edge.callback;
        gpio_edge_state[channel].storage = config->u.in_edge.storage;
        /* The registers are volatile, the state is not: it is complete before the interrupt is enabled */
        rtos_compiler_barrier();

        /*
         * The event is cleared after the last change of the channel, which removes the events of the configuration and
         * those of the former pin. An edge after the clear sets it again, also before INTENSET, and is served.
         */
        NRF_GPIOTE->CONFIG[channel] = edge_config |
                                      ((uint32_t) gpio_polarity[config->u.in_edge.edge] << GPIOTE_CONFIG_POLARITY_Pos);
        NRF_GPIOTE->EVENTS_IN[channel] = 0;
        NRF_GPIOTE->INTENSET = 1UL << channel;

        NVIC_SetPriority(GPIOTE_IRQn, GPIO_EDGE_IRQ_PRIORITY);
        NVIC_EnableIRQ(GPIOTE_IRQn);
        break;
    }
    return 0;
}

void gpio_if_set_value(
    if_gpio_t *iface,
    bool value)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;
    gpio_set_value(gpio->port, gpio->mask, value);
}

bool gpio_if_get_value(
    if_gpio_t *iface)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;
    return gpio_get_value(gpio->port, gpio->mask);
}

/*
 * Reads the events of enabled channels only: a channel that is being configured can have an event without a callback.
 *
 * The clear of an event takes up to four cycles to reach the NVIC (6.1.8, page 104), less than the callback after it.
 */
void GPIOTE_IRQHandler(
    void)
{
    uint32_t channels = NRF_GPIOTE->INTENSET & GPIO_EDGE_CHANNEL_MASK;

    while (channels != 0) {
        uint32_t channel = __builtin_ctz(channels);
        channels &= channels - 1;
        if (NRF_GPIOTE->EVENTS_IN[channel] != 0) {
            /* Before the callback: an edge during the callback raises the interrupt again */
            NRF_GPIOTE->EVENTS_IN[channel] = 0;
            gpio_edge_state[channel].callback(gpio_edge_state[channel].storage);
        }
    }
}
