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

#include "core/interface_types.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "module/io/gpio_out_md.h"

#include "integration/rtos.h"

typedef struct gpio_out_s gpio_out_t;

struct gpio_out_s {
    sc_client_t client;
    if_gpio_t *pin;
    const bool *in;
    bool active_low;
};

static void gpio_out_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void gpio_out_sched_run(
    void *storage)
{
    gpio_out_t *out = storage;

    out->pin->set_value(out->pin, *out->in != out->active_low);
}

MD_STORAGE(gpio_out, gpio_out_t);

int gpio_out_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    gpio_out_t *out = storage;

    out->pin = IF_GPIO(args[GPIO_OUT_ARG_PIN].iface);
    out->active_low = args[GPIO_OUT_ARG_ACTIVE_LOW].const_bool;

    if (lk_request(args[GPIO_OUT_ARG_IN].name, LK_TYPE_BOOL, (const void **) &out->in) < 0) {
        return -1;
    }

    /* The level first: the output starts with off, also where off is high */
    out->pin->set_value(out->pin, out->active_low);
    if (out->pin->configure(out->pin, &(const if_gpio_cf_t) {.mode = GPIO_MODE_OUT}) < 0) {
        return -1;
    }

    sc_register_client(args[GPIO_OUT_ARG_SCHEDULE].sched, &out->client, gpio_out_sched_init, gpio_out_sched_run, out);
    return 0;
}
