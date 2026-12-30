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
 * Runs the chip select of the SPI drivers on a pin in memory, with the calls of a driver in their order.
 */

#include "core/spi_select.h"
#include "core/test/test_interface.h"

#include "greatest.h"

#include <string.h>

typedef struct spi_select_test_pin_s {
    /* First, so the interface is the pin */
    if_gpio_t gpio;
    int status;
    /* The calls in order: H and L for a level, O for the configuration as an output, C for clocks */
    char calls[16];
} spi_select_test_pin_t;

static void spi_select_test_note(
    spi_select_test_pin_t *pin,
    char call)
{
    size_t used = strlen(pin->calls);

    if (used + 1 < sizeof(pin->calls)) {
        pin->calls[used] = call;
    }
}

static int spi_select_test_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    spi_select_test_pin_t *pin = (spi_select_test_pin_t *) iface;

    spi_select_test_note(pin, config->mode == GPIO_MODE_OUT ? 'O' : '?');
    return pin->status;
}

static void spi_select_test_set(
    if_gpio_t *iface,
    bool value)
{
    spi_select_test_note((spi_select_test_pin_t *) iface, value ? 'H' : 'L');
}

#define SPI_SELECT_TEST_PIN                             \
    {                                                   \
        .gpio =                                         \
            {                                           \
                .configure = spi_select_test_configure, \
                .set_value = spi_select_test_set,       \
            },                                          \
    }

static void spi_select_test_transfer(
    const spi_select_t *select,
    spi_select_test_pin_t *pin,
    if_spi_cs_t cs)
{
    spi_select_begin(select, cs);
    spi_select_test_note(pin, 'C');
    spi_select_end(select, cs);
}

/* The pin is high before it is an output: the device sees no low pulse */
TEST spi_select_test_start(
    void)
{
    spi_select_test_pin_t pin = SPI_SELECT_TEST_PIN;
    const if_gpio_handle_t cs = IF_GPIO(test_if_handle(&pin.gpio.header, PP_GPIO));
    spi_select_t select;

    ASSERT_EQ(0, spi_select_configure(&select, &(const if_spi_cf_t) {.cs = cs}));
    ASSERT_STR_EQ("HO", pin.calls);

    pin.status = -1;
    ASSERT_EQ(-1, spi_select_configure(&select, &(const if_spi_cf_t) {.cs = cs}));
    PASS();
}

TEST spi_select_test_levels(
    uint8_t hold_us)
{
    spi_select_test_pin_t pin = SPI_SELECT_TEST_PIN;
    const spi_select_t select = {.cs = &pin.gpio, .hold_us = hold_us};

    spi_select_test_transfer(&select, &pin, SPI_CS_RELEASE);
    ASSERT_STR_EQ("LCH", pin.calls);

    memset(pin.calls, 0, sizeof(pin.calls));
    spi_select_test_transfer(&select, &pin, SPI_CS_KEEP);
    spi_select_test_transfer(&select, &pin, SPI_CS_KEEP);
    ASSERT_STR_EQ("LCLC", pin.calls);
    spi_select_release(&select);
    ASSERT_STR_EQ("LCLCH", pin.calls);

    memset(pin.calls, 0, sizeof(pin.calls));
    spi_select_test_transfer(&select, &pin, SPI_CS_OFF);
    ASSERT_STR_EQ("HC", pin.calls);
    PASS();
}

SUITE(spi_select_suite)
{
    RUN_TEST(spi_select_test_start);
    RUN_TESTp(spi_select_test_levels, 0);
    RUN_TESTp(spi_select_test_levels, 1);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    /* The heap, for the handles */
    rtos_init();
    RUN_SUITE(spi_select_suite);
    GREATEST_MAIN_END();
}
