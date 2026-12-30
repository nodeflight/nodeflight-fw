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
#include "module/math/trigonometry_md.h"

#include "integration/rtos.h"

#include <math.h>

typedef struct trig_s trig_t;

struct trig_s {
    sc_client_t client;
    const float *in;
    float out;
};

/* Op: sine */
static void trig_sch_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}
static void trig_sch_run_sin(
    void *storage)
{
    trig_t *t = storage;
    t->out = sinf(*t->in);
}
MD_STORAGE(trigonometry_sin_f, trig_t);

int trigonometry_sin_f_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    trig_t *t = storage;

    if (lk_register(md, name, &t->out) < 0) {
        return -1;
    }
    if (lk_request(args[TRIGONOMETRY_SIN_F_ARG_IN].name, LK_TYPE_FLOAT, (const void **) &t->in) < 0) {
        return -1;
    }

    sc_register_client(args[TRIGONOMETRY_SIN_F_ARG_SCHEDULE].sched, &t->client, trig_sch_init, trig_sch_run_sin, t);
    return 0;
}
