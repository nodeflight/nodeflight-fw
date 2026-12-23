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
#include "core/link.h"
#include "module/math/calculus_md.h"

#include "integration/rtos.h"

typedef struct integrate_s integrate_t;

struct integrate_s {
    float *in;
    float out;
    float period_sec;
};

/* Common for all binary operations */

static void integrate_sch_init(
    float period_sec,
    void *storage)
{
    integrate_t *integrate = storage;
    integrate->period_sec = period_sec;
}
static void integrate_sch_run(
    void *storage)
{
    integrate_t *integrate = storage;
    integrate->out += integrate->period_sec * *integrate->in;
}
int calculus_int_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    integrate_t *integrate = rtos_malloc(sizeof(integrate_t));

    if (lk_register(md, name, &integrate->out) < 0) {
        return -1;
    }
    if (lk_request(args[CALCULUS_INT_F_ARG_IN].name, LK_TYPE_FLOAT, (void **) &integrate->in) < 0) {
        return -1;
    }

    sc_register_client(args[CALCULUS_INT_F_ARG_SCHEDULE].sched, integrate_sch_init, integrate_sch_run, integrate);
    return 0;
}
