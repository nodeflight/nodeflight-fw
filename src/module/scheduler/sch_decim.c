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
#include "core/scheduler.h"
#include "core/module.h"
#include "core/link.h"
#include "module/scheduler/sch_decim_md.h"

#include "integration/rtos.h"
#include <stddef.h>

MD_NO_STORAGE(sch_decim);

int sch_decim_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    const int32_t factor = args[SCH_DECIM_ARG_DECIMATION_FACTOR].const_int;

    if (factor < 1) {
        cf_error("Decimation %ld, min 1", (long) factor);
        return -1;
    }
    /* TODO: Determine frequency from source */
    return sc_follow(
        args[SCH_DECIM_ARG_SCHEDULE_OUT].sched,
        args[SCH_DECIM_ARG_SCHEDULE_IN].sched,
        factor,
        1.0f / args[SCH_DECIM_ARG_OUT_FREQUENCY].const_int);
}
