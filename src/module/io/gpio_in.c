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
#include "core/interface_types.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "module/io/gpio_in_md.h"

#include "integration/rtos.h"

#include <string.h>

typedef struct gpio_in_s gpio_in_t;

struct gpio_in_s {
    sc_client_t client;
    if_gpio_t *pin;
    bool active_low;
    bool out;
};

/* The words of the argument pull */
static const char *const gpio_in_pulls[] = {
    [GPIO_PULL_NONE] = "none",
    [GPIO_PULL_UP] = "up",
    [GPIO_PULL_DOWN] = "down",
};

static void gpio_in_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void gpio_in_sched_run(
    void *storage)
{
    gpio_in_t *in = storage;

    in->out = in->pin->get_value(in->pin) != in->active_low;
}

MD_STORAGE(gpio_in, gpio_in_t);

int gpio_in_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    gpio_in_t *in = storage;
    unsigned int pull;

    for (pull = 0; strcmp(gpio_in_pulls[pull], args[GPIO_IN_ARG_PULL].name) != 0;) {
        pull++;
        if (pull == sizeof(gpio_in_pulls) / sizeof(gpio_in_pulls[0])) {
            cf_error("Pull %s, need none, up, down", args[GPIO_IN_ARG_PULL].name);
            return -1;
        }
    }

    in->pin = IF_GPIO(args[GPIO_IN_ARG_PIN].iface);
    in->active_low = args[GPIO_IN_ARG_ACTIVE_LOW].const_bool;
    in->out = false;

    if (lk_register(md, name, &in->out) < 0) {
        return -1;
    }
    if (in->pin->configure(
            in->pin,
            &(const if_gpio_cf_t) {
                .mode = GPIO_MODE_IN,
                .u.in =
                    {
                        .pull = (if_gpio_pull_t) pull,
                    },
            }) < 0) {
        return -1;
    }

    sc_register_client(args[GPIO_IN_ARG_SCHEDULE].sched, &in->client, gpio_in_sched_init, gpio_in_sched_run, in);
    return 0;
}
