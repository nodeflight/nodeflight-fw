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

#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "lib/arming.h"
#include "module/arming/arming_gate.h"
#include "module/arming/arming_gate_md.h"

#include "integration/rtos.h"

typedef struct arming_gate_s arming_gate_t;

struct arming_gate_s {
    sc_client_t client;
    const bool *pre_arm;
    const bool *arm;
    const bool *arm_criteria;
    const bool *run_criteria;

    arming_gate_state_t state;
    model_time_t last_run;
    arming_permit_t out;
};

arming_gate_state_t arming_gate_next(
    arming_gate_state_t state,
    arming_gate_inputs_t in)
{
    if (!in.run_criteria) {
        return ARMING_GATE_BLOCKED;
    }

    switch (state) {
    case ARMING_GATE_READY:
        if (in.arm) {
            return ARMING_GATE_BLOCKED;
        }
        return in.pre_arm ? ARMING_GATE_PRE_ARMED : ARMING_GATE_READY;

    case ARMING_GATE_PRE_ARMED:
        if (in.arm) {
            return (in.pre_arm && in.arm_criteria) ? ARMING_GATE_ARMED : ARMING_GATE_BLOCKED;
        }
        return in.pre_arm ? ARMING_GATE_PRE_ARMED : ARMING_GATE_READY;

    case ARMING_GATE_ARMED:
        return in.arm ? ARMING_GATE_ARMED : ARMING_GATE_BLOCKED;

    case ARMING_GATE_BLOCKED:
    default: /* A memory error */
        return (in.pre_arm || in.arm) ? ARMING_GATE_BLOCKED : ARMING_GATE_READY;
    }
}

bool arming_gate_is_late(
    model_time_t last_run,
    model_time_t now)
{
    /* In whole milliseconds, as a permit counts: the gate must not go on once a permit from its last run has ended */
    return model_time_get_ms(now) - model_time_get_ms(last_run) >= ARMING_LIFETIME_MS;
}

static void arming_gate_sched_init(
    float period_sec,
    void *storage)
{
    /* Do nothing */
}

static void arming_gate_sched_run(
    void *storage)
{
    arming_gate_t *gate = storage;
    model_time_t now = model_time_now();

    /* The last permit has ended: the consumers must not start again without a new sequence */
    if (arming_gate_is_late(gate->last_run, now)) {
        gate->state = ARMING_GATE_BLOCKED;
    }
    gate->last_run = now;
    gate->state = arming_gate_next(
        gate->state,
        (arming_gate_inputs_t) {
            .pre_arm = *gate->pre_arm,
            .arm = *gate->arm,
            .arm_criteria = *gate->arm_criteria,
            .run_criteria = *gate->run_criteria,
        });
    if (gate->state == ARMING_GATE_ARMED) {
        arming_issue(&gate->out);
    } else {
        arming_revoke(&gate->out);
    }
}

MD_STORAGE(arming_gate, arming_gate_t);

int arming_gate_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    arming_gate_t *gate = storage;

    gate->state = ARMING_GATE_BLOCKED;
    gate->last_run = model_time_now();
    arming_revoke(&gate->out);
    if (lk_register(md, name, &gate->out) < 0 ||
        lk_request(args[ARMING_GATE_ARG_PRE_ARM].name, LK_TYPE_BOOL, (const void **) &gate->pre_arm) < 0 ||
        lk_request(args[ARMING_GATE_ARG_ARM].name, LK_TYPE_BOOL, (const void **) &gate->arm) < 0 ||
        lk_request(args[ARMING_GATE_ARG_ARM_CRITERIA].name, LK_TYPE_BOOL, (const void **) &gate->arm_criteria) < 0 ||
        lk_request(args[ARMING_GATE_ARG_RUN_CRITERIA].name, LK_TYPE_BOOL, (const void **) &gate->run_criteria) < 0) {
        return -1;
    }

    sc_register_client(
        args[ARMING_GATE_ARG_SCHEDULE].sched, &gate->client, arming_gate_sched_init, arming_gate_sched_run, gate);
    return 0;
}
