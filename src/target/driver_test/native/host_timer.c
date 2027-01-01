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
 * host_timer - a timer that starts a schedule, for the check of the driver tests without a board
 *
 * The period is a whole number of milliseconds. Nothing keeps it exact: a program that gets too little of the computer
 * loses ticks.
 */

#include "target/driver_test/native/host_timer.h"

#include "core/peripheral.h"
#include "integration/rtos.h"

#include <stddef.h>

/* Not in integration/sys_allocation.h, which has the tasks of the firmware. Above all schedules, as an interrupt */
#define SYS_ALLOCATION_TASK_HOST_TIMER "host_timer", 256, SYS_ALLOCATION_SENSOR_PRIORITY

/* The configured timers, for the one task of all */
static host_timer_if_t *volatile host_timer_first;

static void host_timer_task(
    void *storage)
{
    host_timer_if_t *timer;
    uint32_t ms;

    for (ms = 1;; ms++) {
        rtos_delay(rtos_ms_to_ticks(1));
        for (timer = host_timer_first; timer != NULL; timer = timer->next) {
            if (ms % timer->period_ms == 0) {
                /* A task has no other way to a trigger, and the native target takes the call from one */
                sc_trigger_from_isr(&timer->trigger);
            }
        }
    }
}

static int host_timer_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    host_timer_if_t *timer = (host_timer_if_t *) iface;
    bool is_first = host_timer_first == NULL;

    if (config->mode != PWM_MODE_TICK || config->u.tick.frequency_hz > 1000 || timer->period_ms != 0) {
        return -1;
    }
    timer->period_ms = 1000 / config->u.tick.frequency_hz;
    timer->trigger = config->u.tick.trigger;
    timer->next = host_timer_first;
    host_timer_first = timer;
    if (is_first) {
        RTOS_TASK_SYSTEM(HOST_TIMER, NULL, host_timer_task, NULL);
    }
    return 0;
}

static float host_timer_get_period_sec(
    const if_pwm_t *iface)
{
    return (float) ((const host_timer_if_t *) iface)->period_ms / 1000.0f;
}

int host_timer_init(
    if_header_t *iface)
{
    host_timer_if_t *timer = (host_timer_if_t *) iface;

    timer->header.configure = host_timer_configure;
    timer->header.get_period_sec = host_timer_get_period_sec;
    return 0;
}
