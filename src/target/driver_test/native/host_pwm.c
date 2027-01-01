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
 * host_pwm - an output with cyclic pulses in steps of a tick, for the check of the driver tests without a board
 *
 * The line leads to host_edge. Without bursts, as the chips whose timer has none. With the environment variable
 * host_pwm_error, hold_low() does nothing.
 */

#include "target/driver_test/native/host_pwm.h"

#include "core/peripheral.h"

#include <stdint.h>
#include <stdlib.h>

/* Not in integration/sys_allocation.h, which has the tasks of the firmware. Above all schedules, as an interrupt */
#define SYS_ALLOCATION_TASK_HOST_PWM "host_pwm", 256, SYS_ALLOCATION_SENSOR_PRIORITY

#define HOST_PWM_TICKS_MAX UINT16_MAX

/* The line, which only one output drives */
static struct {
    /* NULL until the output is configured */
    rtos_task_t *task;
    uint32_t frequency_hz;
    uint32_t period_ticks;
    volatile uint32_t width;
    volatile bool held;
    volatile bool level;

    if_gpio_edge_t edge;
    rtos_event_t event;
} host_pwm_line;

bool host_pwm_get_line(
    if_gpio_pull_t pull)
{
    return host_pwm_line.task != NULL ? host_pwm_line.level : pull == GPIO_PULL_UP;
}

void host_pwm_set_event(
    if_gpio_edge_t edge,
    rtos_event_t event)
{
    rtos_critical_enter();
    host_pwm_line.edge = edge;
    host_pwm_line.event = event;
    rtos_critical_exit();
}

static void host_pwm_drive(
    bool level)
{
    bool changes = level != host_pwm_line.level;
    bool counts = host_pwm_line.edge == GPIO_EDGE_BOTH || (host_pwm_line.edge == GPIO_EDGE_RISING) == level;

    host_pwm_line.level = level;
    if (changes && counts && host_pwm_line.event.task != NULL) {
        rtos_task_notify(host_pwm_line.event.task, RTOS_NOTIFY_EVENT, host_pwm_line.event.bits);
    }
}

static void host_pwm_task(
    void *storage)
{
    uint32_t period = rtos_ms_to_ticks(1000 / host_pwm_line.frequency_hz);

    for (;;) {
        uint32_t high = host_pwm_line.width * period / host_pwm_line.period_ticks;

        host_pwm_drive(high > 0 && !host_pwm_line.held);
        if (high > 0) {
            rtos_delay(high);
        }
        if (high < period) {
            host_pwm_drive(false);
            rtos_delay(period - high);
        }
    }
}

static int host_pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    if (config->mode != PWM_MODE_CYCLIC || config->u.cyclic.frequency_hz > 100 || host_pwm_line.task != NULL ||
        config->u.cyclic.period_ticks_min > HOST_PWM_TICKS_MAX) {
        return -1;
    }
    host_pwm_line.frequency_hz = config->u.cyclic.frequency_hz;
    host_pwm_line.period_ticks = config->u.cyclic.period_ticks_min;
    RTOS_TASK_SYSTEM(HOST_PWM, &host_pwm_line.task, host_pwm_task, NULL);
    return 0;
}

static uint32_t host_pwm_get_period_ticks(
    const if_pwm_t *iface)
{
    return host_pwm_line.period_ticks;
}

static float host_pwm_get_period_sec(
    const if_pwm_t *iface)
{
    return 1.0f / (float) host_pwm_line.frequency_hz;
}

static void host_pwm_set_width(
    if_pwm_t *iface,
    uint32_t width)
{
    host_pwm_line.width = width < host_pwm_line.period_ticks ? width : host_pwm_line.period_ticks;
}

static int host_pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    return -1;
}

static int host_pwm_receive(
    if_pwm_t *iface,
    uint32_t *widths,
    uint16_t count)
{
    return -1;
}

static void host_pwm_hold_low(
    if_pwm_t *iface)
{
    if (getenv("host_pwm_error") == NULL) {
        host_pwm_line.held = true;
        host_pwm_line.level = false;
    }
}

int host_pwm_init(
    if_header_t *iface)
{
    host_pwm_if_t *pwm = (host_pwm_if_t *) iface;

    pwm->header.configure = host_pwm_configure;
    pwm->header.get_period_ticks = host_pwm_get_period_ticks;
    pwm->header.get_period_sec = host_pwm_get_period_sec;
    pwm->header.set_width = host_pwm_set_width;
    pwm->header.send = host_pwm_send;
    pwm->header.receive = host_pwm_receive;
    pwm->header.hold_low = host_pwm_hold_low;
    return 0;
}
