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
#include "platform/stm32/peripheral/gpio.h"
#include "platform/stm32/resource/gpio.h"

#include "stm32.h"

#define EXTI_IRQ_PRIORITY 7

typedef struct gpio_edge_state_s gpio_edge_state_t;

struct gpio_edge_state_s {
    void (*edge_callback)(void *storage);
    void *edge_storage;
};

static int gpio_if_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config);

static void gpio_if_set_value(
    if_gpio_t *iface,
    bool value);

static bool gpio_if_get_value(if_gpio_t *iface);

/* Even though there are more channels in EXTI, only 16 is used for pins */
static gpio_edge_state_t edge_state[16] = {0};

/* Mapping for exti pin and line reference */
static const uint32_t exti_line[16] = {
    LL_SYSCFG_EXTI_LINE0,
    LL_SYSCFG_EXTI_LINE1,
    LL_SYSCFG_EXTI_LINE2,
    LL_SYSCFG_EXTI_LINE3,
    LL_SYSCFG_EXTI_LINE4,
    LL_SYSCFG_EXTI_LINE5,
    LL_SYSCFG_EXTI_LINE6,
    LL_SYSCFG_EXTI_LINE7,
    LL_SYSCFG_EXTI_LINE8,
    LL_SYSCFG_EXTI_LINE9,
    LL_SYSCFG_EXTI_LINE10,
    LL_SYSCFG_EXTI_LINE11,
    LL_SYSCFG_EXTI_LINE12,
    LL_SYSCFG_EXTI_LINE13,
    LL_SYSCFG_EXTI_LINE14,
    LL_SYSCFG_EXTI_LINE15};

static const uint32_t exti_irqn[16] = {
    EXTI0_IRQn,
    EXTI1_IRQn,
    EXTI2_IRQn,
    EXTI3_IRQn,
    EXTI4_IRQn,
    EXTI9_5_IRQn,
    EXTI9_5_IRQn,
    EXTI9_5_IRQn,
    EXTI9_5_IRQn,
    EXTI9_5_IRQn,
    EXTI15_10_IRQn,
    EXTI15_10_IRQn,
    EXTI15_10_IRQn,
    EXTI15_10_IRQn,
    EXTI15_10_IRQn,
    EXTI15_10_IRQn};

static const uint32_t gpio_pull[] = {
    [GPIO_PULL_NONE] = LL_GPIO_PULL_NO,
    [GPIO_PULL_UP] = LL_GPIO_PULL_UP,
    [GPIO_PULL_DOWN] = LL_GPIO_PULL_DOWN,
};

static const uint8_t gpio_trigger[] = {
    [GPIO_EDGE_RISING] = LL_EXTI_TRIGGER_RISING,
    [GPIO_EDGE_FALLING] = LL_EXTI_TRIGGER_FALLING,
    [GPIO_EDGE_BOTH] = LL_EXTI_TRIGGER_RISING_FALLING,
};

/* Masks the line and stops its triggers and pending flag, so the interrupt does not read its state */
static void gpio_exti_stop(
    uint32_t mask)
{
    LL_EXTI_DisableIT_0_31(mask);
    LL_EXTI_DisableRisingTrig_0_31(mask);
    LL_EXTI_DisableFallingTrig_0_31(mask);
    LL_EXTI_ClearFlag_0_31(mask);
}

int gpio_init(
    if_header_t *iface)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;
    if_rs_t *rs = &gpio->header.header.rscs[GPIO_ARG_PIN];

    gpio->header.configure = gpio_if_configure;
    gpio->header.set_value = gpio_if_set_value;
    gpio->header.get_value = gpio_if_get_value;

    if (!gpio_get_pin(rs, &gpio->port, &gpio->mask)) {
        return -1;
    }
    return 0;
}

int gpio_if_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;
    /* The EXTI line of a pin is its number in the port; SYSCFG selects the port of each line */
    uint8_t line = __builtin_ctz(gpio->mask);
    uint8_t port = gpio_port_index(gpio->port);
    gpio_edge_state_t *st = &edge_state[line];
    /* A claimed line belongs to the port SYSCFG selects for it, so the same pin may configure again */
    bool owned = st->edge_callback != NULL && LL_SYSCFG_GetEXTISource(exti_line[line]) == port;

    if (config->mode == GPIO_MODE_IN_EDGE && st->edge_callback != NULL && !owned) {
        cf_error("EXTI line %d busy", (int) line);
        return -1;
    }

    if (owned) {
        gpio_exti_stop(gpio->mask);
        st->edge_callback = NULL;
    }

    switch (config->mode) {
    case GPIO_MODE_OUT:
        gpio_configure_out(gpio->port, gpio->mask);
        break;

    case GPIO_MODE_IN:
        gpio_configure_in(gpio->port, gpio->mask, gpio_pull[config->u.in.pull]);
        break;

    case GPIO_MODE_IN_EDGE:
        gpio_configure_in(gpio->port, gpio->mask, gpio_pull[config->u.in_edge.pull]);

        st->edge_callback = config->u.in_edge.callback;
        st->edge_storage = config->u.in_edge.storage;

        /* The port first: an enabled line of another port would interrupt for the wrong pin */
        LL_SYSCFG_SetEXTISource(port, exti_line[line]);
        LL_EXTI_Init(&(LL_EXTI_InitTypeDef) {
            .Line_0_31 = gpio->mask,
            .LineCommand = ENABLE,
            .Mode = LL_EXTI_MODE_IT,
            .Trigger = gpio_trigger[config->u.in_edge.edge],
        });

        NVIC_SetPriority(exti_irqn[line], EXTI_IRQ_PRIORITY);
        NVIC_EnableIRQ(exti_irqn[line]);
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

/* Serves the pending lines of the mask of one vector; the other lines belong to other vectors */
static inline void gpio_exti_serve(
    uint32_t lines)
{
    uint32_t pending = LL_EXTI_ReadFlag_0_31(lines);
    LL_EXTI_ClearFlag_0_31(pending);

    while (pending != 0) {
        uint32_t line = __builtin_ctz(pending);
        pending &= pending - 1;
        edge_state[line].edge_callback(edge_state[line].edge_storage);
    }
}

/* *INDENT-OFF* */
void EXTI0_IRQHandler(
    void)
{
    gpio_exti_serve(LL_EXTI_LINE_0);
}
void EXTI1_IRQHandler(
    void)
{
    gpio_exti_serve(LL_EXTI_LINE_1);
}
void EXTI2_IRQHandler(
    void)
{
    gpio_exti_serve(LL_EXTI_LINE_2);
}
void EXTI3_IRQHandler(
    void)
{
    gpio_exti_serve(LL_EXTI_LINE_3);
}
void EXTI4_IRQHandler(
    void)
{
    gpio_exti_serve(LL_EXTI_LINE_4);
}
void EXTI9_5_IRQHandler(
    void)
{
    gpio_exti_serve(0x000003e0);
}
void EXTI15_10_IRQHandler(
    void)
{
    gpio_exti_serve(0x0000fc00);
}
/* *INDENT-ON* */
