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
#include "core/log.h"
#include "platform/rp2350/peripheral/gpio.h"
#include "platform/rp2350/resource/gpio.h"

#include "integration/rtos.h"

#include "RP2350.h"
#include "hardware/resets.h"
#include "hardware/structs/io_bank0.h"
#include "hardware/structs/sysinfo.h"

/* All pages are of the RP2350 datasheet, edition 2026-11-19 */

#define GPIO_EDGE_IRQ_PRIORITY 7

#define GPIO_NUM_PINS 48

/* CHIP_ID.REVISION of A2, the only revision with the erratum RP2350-E9 (C.1, page 1349; page 1358) */
#define GPIO_REVISION_A2 2

/* The registers of the interrupts have 4 events for each of 8 pins (INTR0, page 622) */
#define GPIO_EVENT_REG(pin)         ((pin) / 8)
#define GPIO_EVENT_BITS(pin, event) ((uint32_t) (event) << ((pin) % 8 * 4))
#define GPIO_EVENT_EDGES            (IO_BANK0_INTR0_GPIO0_EDGE_LOW_BITS | IO_BANK0_INTR0_GPIO0_EDGE_HIGH_BITS)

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

/* Valid for the pins with an event enabled in PROC0_INTE */
static gpio_edge_state_t edge_state[GPIO_NUM_PINS];

static const uint32_t gpio_pull[] = {
    [GPIO_PULL_NONE] = GPIO_PAD_PULL_NONE,
    [GPIO_PULL_UP] = GPIO_PAD_PULL_UP,
    [GPIO_PULL_DOWN] = GPIO_PAD_PULL_DOWN,
};

static const uint8_t gpio_event[] = {
    [GPIO_EDGE_RISING] = IO_BANK0_INTR0_GPIO0_EDGE_HIGH_BITS,
    [GPIO_EDGE_FALLING] = IO_BANK0_INTR0_GPIO0_EDGE_LOW_BITS,
    [GPIO_EDGE_BOTH] = GPIO_EVENT_EDGES,
};

int gpio_init(
    if_header_t *iface)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;

    gpio->header.configure = gpio_if_configure;
    gpio->header.set_value = gpio_if_set_value;
    gpio->header.get_value = gpio_if_get_value;

    if (!gpio_get_pin(&gpio->header.header.rscs[GPIO_ARG_PIN], &gpio->pin)) {
        return -1;
    }
    gpio_unreset();
    return 0;
}

/* Warns of a pull-down that does not pull the pin low: resource/gpio.c has the details */
static void gpio_check_pull(
    if_gpio_pull_t pull)
{
    if (pull != GPIO_PULL_DOWN) {
        return;
    }
    unreset_block_mask_wait_blocking(RESETS_RESET_SYSINFO_BITS);
    if ((sysinfo_hw->chip_id & SYSINFO_CHIP_ID_REVISION_BITS) >> SYSINFO_CHIP_ID_REVISION_LSB == GPIO_REVISION_A2) {
        log_synced_println("[gpio warning]: No pull-down on A2, needs external 8.2 kOhm");
    }
}

int gpio_if_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    gpio_if_t *gpio = (gpio_if_t *) iface;
    uint8_t pin = gpio->pin;
    uint32_t reg = GPIO_EVENT_REG(pin);
    gpio_edge_state_t *st = &edge_state[pin];

    /* From here on, the interrupt does not read the state of the pin, and the edges of the change do not count */
    hw_clear_bits(&io_bank0_hw->proc0_irq_ctrl.inte[reg], GPIO_EVENT_BITS(pin, GPIO_EVENT_EDGES));
    rtos_compiler_barrier();

    switch (config->mode) {
    case GPIO_MODE_OUT:
        gpio_configure_out(pin);
        break;

    case GPIO_MODE_IN:
        gpio_check_pull(config->u.in.pull);
        gpio_configure_in(pin, gpio_pull[config->u.in.pull]);
        break;

    case GPIO_MODE_IN_EDGE:
        gpio_check_pull(config->u.in_edge.pull);
        gpio_configure_in(pin, gpio_pull[config->u.in_edge.pull]);

        st->edge_callback = config->u.in_edge.callback;
        st->edge_storage = config->u.in_edge.storage;
        rtos_compiler_barrier();

        /* INTR latches the edges while they are not enabled too; a write of 1 clears one (9.5, page 543) */
        io_bank0_hw->intr[reg] = GPIO_EVENT_BITS(pin, GPIO_EVENT_EDGES);
        hw_set_bits(&io_bank0_hw->proc0_irq_ctrl.inte[reg], GPIO_EVENT_BITS(pin, gpio_event[config->u.in_edge.edge]));

        NVIC_SetPriority(IO_IRQ_BANK0_IRQn, GPIO_EDGE_IRQ_PRIORITY);
        NVIC_EnableIRQ(IO_IRQ_BANK0_IRQn);
        break;
    }
    return 0;
}

void gpio_if_set_value(
    if_gpio_t *iface,
    bool value)
{
    gpio_set_value(((gpio_if_t *) iface)->pin, value);
}

bool gpio_if_get_value(
    if_gpio_t *iface)
{
    return gpio_get_value(((gpio_if_t *) iface)->pin);
}

/*
 * The summary registers have one bit per pin with an enabled event, GPIO 0 to 31 and 32 to 47 (page 613). GPIO_NSMASK,
 * 0 after a reset, gives all pins to the Secure interrupt (10.6.1, page 741). An edge between the clear and the
 * callback raises the interrupt again.
 */
void IO_IRQ_BANK0_Handler(
    void)
{
    uint32_t word;

    for (word = 0; word < 2; word++) {
        uint32_t pending = io_bank0_hw->irqsummary_proc0_secure[word];

        while (pending != 0) {
            uint32_t pin = word * 32 + __builtin_ctz(pending);
            pending &= pending - 1;
            io_bank0_hw->intr[GPIO_EVENT_REG(pin)] = GPIO_EVENT_BITS(pin, GPIO_EVENT_EDGES);
            edge_state[pin].edge_callback(edge_state[pin].edge_storage);
        }
    }
}
