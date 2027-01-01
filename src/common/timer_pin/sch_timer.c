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

#include "core/scheduler.h"
#include "core/config.h"
#include "core/module.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "common/timer_pin/sch_timer_md.h"

#include "integration/rtos.h"

/* The period is rounded to a whole tick, so the rate is within 0.5 % */
#define SCH_TIMER_PERIOD_TICKS_MIN 100

MD_NO_STORAGE(sch_timer);

int sch_timer_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    if_pwm_handle_t timer = IF_PWM(args[SCH_TIMER_ARG_TIMER].iface);
    sc_t *sched = args[SCH_TIMER_ARG_SCHEDULE].sched;
    int32_t frequency = args[SCH_TIMER_ARG_FREQUENCY].const_int;
    int status;

    /* Also the period of the schedule is calculated from it */
    if (frequency < 1) {
        cf_error("Frequency %ld, need >=1", (long) frequency);
        return -1;
    }

    /* Before the timer, which a schedule with another source must not get. The timer knows its real period only after */
    if (sc_configure_source(sched, 1.0f / (float) frequency) < 0) {
        return -1;
    }

    status = if_pwm_configure(
        timer,
        &(const if_pwm_cf_t) {
            .mode = PWM_MODE_TICK,
            .u.tick =
                {
                    .frequency_hz = frequency,
                    .period_ticks_min = SCH_TIMER_PERIOD_TICKS_MIN,
                    .trigger = sc_get_trigger(sched),
                },
        });
    if (status != 0) {
        return -1;
    }
    sc_set_period(sched, if_pwm_get_period_sec(timer));

    return 0;
}
