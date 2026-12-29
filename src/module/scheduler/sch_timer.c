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
#include "core/module.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "module/scheduler/sch_timer_md.h"

#include "integration/rtos.h"

/* The period is rounded to a whole tick, so the rate is within 0.5 % */
#define SCH_TIMER_PERIOD_TICKS_MIN 100

typedef struct sch_timer_s sch_timer_t;

struct sch_timer_s {
    if_pwm_t *if_timer;
    sc_t *scheduler;
};

void sch_timer_trigger(
    uint32_t *values,
    void *storage);

MD_STORAGE(sch_timer, sch_timer_t);

int sch_timer_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    sch_timer_t *schtm = storage;
    int status;

    schtm->if_timer = IF_PWM(args[SCH_TIMER_ARG_TIMER].iface);
    schtm->scheduler = args[SCH_TIMER_ARG_SCHEDULE].sched;

    /* Before the timer, which a schedule with another source must not get. The timer knows its real period only after */
    if (sc_configure_source(schtm->scheduler, 1.0f / args[SCH_TIMER_ARG_FREQUENCY].const_int) < 0) {
        return -1;
    }

    status = schtm->if_timer->configure(
        schtm->if_timer,
        &(const if_pwm_cf_t) {
            .mode = PWM_MODE_CYCLIC,
            .u.cyclic =
                {
                    .frequency_hz = args[SCH_TIMER_ARG_FREQUENCY].const_int,
                    .period_ticks_min = SCH_TIMER_PERIOD_TICKS_MIN,
                    .pulses_count = 1,
                    .update_values_cb = sch_timer_trigger,
                    .storage = schtm,
                },
        });
    if (status != 0) {
        return -1;
    }
    sc_set_period(schtm->scheduler, schtm->if_timer->get_period_sec(schtm->if_timer));

    return 0;
}

void sch_timer_trigger(
    uint32_t *values,
    void *storage)
{
    sch_timer_t *schtm = storage;
    *values = 0;
    sc_trigger_from_isr(schtm->scheduler);
}
